# Version History — "Shipped in" Roadmap (archived)

> Archived from `README.md` as of commit `cb417a7^` (e93fea4), the last revision before the
> Jun 18 2026 user-first README rewrite removed it. This is the full chronological "Shipped in"
> log from v0.1.0 through v0.16.0. Newest entries belong at the **bottom** (chronological order).
>
> Not maintained in the current README — kept here for history. Append v0.16.1+ entries below v0.16.0 if continuing.

## Roadmap

### Shipped in v0.1.0 *(untagged — development milestone)* — 2026-04-19 16:27 UTC

- **Phase 1 — LVGL UI on Tab5 ST7123 display.** Initial hardware bring-up: BSP init, PI4IO expander, MIPI-DSI panel, LVGL canvas running on the ESP32-P4. No radio connectivity yet — blank canvas, but the display pipeline was alive.

### Shipped in v0.2.0 *(untagged — development milestone)* — 2026-05-22 10:58 UTC

- **Phase 2.1** — USB Host running; QMX (STM32 VID=0x0483, PID=0xA34C) enumerates — 5 interfaces (CDC + UAC composite), 268-byte config descriptor.
- **Phase 2.2** — CDC-ACM open at 38400 baud; `ID;` → `ID020;` round-trip confirms Kenwood CAT emulation.
- **Phase 2.3** — Live frequency display via `FA;` polling. (Discovery: the Kenwood FA response is 14 bytes, not 15.)

### Shipped in v0.3.0 *(untagged — development milestone)* — 2026-05-22 13:32 UTC

- **Phase 3.1** — QMX USB descriptors confirmed: 5 interfaces; UAC IF3 alt1 EP 0x83 isoc mps=300 carries receive I/Q; IF4 alt1 EP 0x03 carries TX audio.
- **Phase 3.2** — UAC audio streaming from QMX: 48 kHz 2-ch 24-bit packed PCM at ~48000 pairs/s, coexisting with CDC-ACM. Key fix: `create_background_task = true` in `uac_host_install`; without this, UAC and CAT fight the USB host and audio drops. UAC component forked to `components/` to preserve the patch.
- **Phase 3.3** — Ring-buffered int16 stereo samples + stub DSP consumer task; producer/consumer balanced at 48000 pairs/s with no drops.

### Shipped in v0.4.0 *(untagged — development milestone)* — 2026-05-22 15:31 UTC

- **Phase 4.1** — esp-dsp integration: 1024-pt complex FFT with Blackman-Harris window, self-test passed (bin 100 detected, <1 ms).
- **Phase 4.2** — Real-time FFT replaces stub consumer: 1024-pt complex I/Q FFT running at 48 frames/s with no drops; spectrum data published via mutex for the render task.

### Shipped in v0.5.0 *(untagged — development milestone)* — 2026-05-25 18:19 UTC

The full display pipeline assembled end-to-end, plus touch-to-tune and landscape rotation:

- **Phase 5.1** — Real-time spectrum line graph at 30 Hz; fftshift maps bin order for the panadapter view.
- **Phase 5.2** — Waterfall with classic SDR thermal gradient; double-height 2× canvas scroll trick (no memmove, ~130 µs/tick instead of ~92 ms).
- **Phase 5.3** — Black label band with absolute frequency-offset tick marks and dB grid lines.
- **Phase 5.4** — EMA spectrum smoothing (α = 0.4) and autoscaling dB range (superseded by 5.5).
- **Phase 5.5** — Static −130/−30 dBm range following the manual Ref/Range convention of commercial SDRs; correct 24-bit → 16-bit scaling (continuous autoscale removed — it actively hid signal-vs-noise dynamics).
- **Phase 5.6** — One-pole IIR DC blocker on the I/Q stream before FFT.
- **Phase 5.7** — Polling `audio_task` on core 0 + drain loop; eliminates the slow ~13 s noise-floor-pumping cycle caused by the event-driven UAC path starving the FFT input with truncated chunks.
- **Phase 5.8** — dBm calibration: `DSP_DB_CALIBRATION_OFFSET = −148 dB` measured on a dummy load so the noise floor reads −130 dBm (S9 = −73 dBm).
- **Phase 5.9** — Larger fonts; continuous green spectrum curve with dim fill below, matching the design mockup.
- **Phase 5.10A–I** — CAT mode polling (FA/MD/FW round-robin at 50 ms); band derivation from VFO; real absolute-MHz frequency axis; S-meter; settings drawer with dB/EMA sliders and presets; 12 kHz IF offset compensation (VFO signal centered visually); waterfall auto-floor tracking; mode-aware tune snap (USB 500 Hz, CW 10 Hz, FT8 100 Hz); passband indicator lines from CAT FW; faster CAT poll + optimistic touch-to-tune; bigger touch targets (80×80 buttons).
- **Phase 6.1** — Touch-to-tune via CAT `FA;` with live cyan drag cursor.
- **Phase 6.2** — Landscape rotation 1280×720 via LVGL software rotation (`lv_display_set_rotation`, ~50% FPS cost, ~13 fps vs ~22 fps portrait — acceptable for a panadapter).
- **Cold-boot fix** — PI4IO I/O expander (holds LCD_RST / TP_RST low at chip power-on) must be initialised explicitly before display bring-up; soft resets mask the bug because the expander retains state across ESP32 resets.

### Shipped in v0.6.0 *(first tagged release)* — 2026-05-25 18:25 UTC

- **Panadapter feature-complete** through Phase 5.10I. First release distributed as a merged flashable binary. All display, DSP, CAT, and touch subsystems working end-to-end on real hardware with no developer tools required to flash.

### Shipped in v0.6.1 — 2026-05-26 12:54 UTC

- **Phase 5.10J** — Auto-enable QMX I/Q mode (`Q9 1;`) on CAT link-up, so the QMX starts streaming baseband I/Q immediately without requiring a manual menu step each session.

### Shipped in v0.7.0 — 2026-05-27 13:18 UTC

- **Hidden long-press screenshot** (Phase 5.11). Top-left 80x80 corner, 1 sec hold. Base64 streamed over UART; Python decoder saves PNG to `~/Downloads`.
- **I/Q balance correction** (Phases A–C). Gram-Schmidt blind adaptive image-rejection; toggle in settings drawer.
- **NVS settings persistence**. dB range, EMA alpha and IQ toggle survive reboots. Debounced flush minimises flash wear.
### Shipped in v0.8.0 — 2026-05-28 22:01 UTC

- **WiFi STA + on-screen credential UI.** ESP32-C6 co-processor over `esp_hosted` SDIO; SSID/password entered via a full-screen LVGL modal launched from the settings drawer; creds persist to NVS, no rebuild required to change networks. SNTP syncs UTC on connect — this is the prerequisite for onboard FT8 decoding.
### Shipped in v0.8.1 — 2026-05-29 07:45 UTC

- **Bottom status bar.** Battery indicator (level + charging) and WiFi state (SSID + RSSI in dBm) replace the dev-only FPS/PSRAM/IRAM line. Battery readout is stubbed pending INA226 wiring (see N6HAN's qrp_companion for the planned approach).
- **Drawer polish.** Drawer widened from 400 px to 520 px; IQ Balance row moved up under the title; presets (HF Normal / HF DX / Strong Sig) laid out side-by-side in a single row; on-screen keyboard buttons darker for better contrast.
- **Larger fonts.** Top-bar and bottom-bar text bumped from Montserrat 20 to Montserrat 24 to match the drawer.
### Shipped in v0.8.2 — 2026-05-29 12:23 UTC

- **Battery charging enabled.** The Tab5 BSP defines `bsp_set_charge_en()` but never calls it; v0.8.2 wires it (with QuickCharge negotiation) into `app_main` so the cell actually tops up when USB-C is connected.
- **Real INA226 battery readout.** Bottom bar now shows the actual battery percentage and charge state. Small dedicated I2C driver (`main/util/ina226.c`) reads the INA226 at address 0x41 on the main BSP bus. Voltage-to-SoC math and charging-detection thresholds informed by Zhenxing Han (N6HAN)'s qrp_companion battery indicator notes, in particular that on the Tab5 INA226 polarity is inverted vs the M5Unified docstring (negative shunt current = charging).
- **Last VFO persisted.** The last QMX frequency is saved to NVS on every CAT FA update (debounced, no flash churn) and shown immediately at boot. CAT then corrects within ~50 ms if the QMX has moved while the Tab5 was off.
- **Build noise cleanup.** Stale forward declaration removed; two BSP unused-variable warnings silenced with `(void)` casts.
### Shipped in v0.9.0 — 2026-05-30 13:46 UTC

- **Web UI.** Phase 1 + Phase 2 + Phase 3 of the remote panadapter front-end landed together: an HTTP status page on `/`, a polled `/api/status` JSON endpoint, and a binary `/ws` WebSocket streaming the live spectrum at ~10 fps. The browser canvas renders a continuous-curve spectrum (matching the device aesthetic) and a full waterfall with auto-tracking noise floor. See [Quick start: web UI](#quick-start-web-ui).
- **Unified visual identity.** Tab5 device and browser now share the same thermal waterfall palette (black→dark blue→teal→green→yellow→red), the same auto-tracking floor maths (median + 6 dB bias, 30 dB dynamic range above floor), and the same closed-polyline spectrum rendering. A signal of given strength looks the same in both places.
- **Pixel-perfect screenshots.** The Phase 5.11 long-press screenshot infrastructure now reliably round-trips through `tools/screenshot_decode.py` — the headline image of this README is its own output.
- **ESP-DSP fallback to portable C FFT.** The ESP32-P4 PIE/vector FFT (`dsps_fft2r_fc32_arp4.S`) crashed deterministically under sustained WebSocket load; falling back to `CONFIG_DSP_ANSI=y` removed the failure mode at the cost of ~10% FPS (35–42 vs 40–45). TODO: revisit once upstream esp-dsp PIE preemption handling matures.
### Shipped in v0.9.2 — 2026-05-30 16:56 UTC

- **Flat-spectrum mode.** The spectrum trace can now render against a per-bin tracked noise floor instead of absolute dBm. Noise variance collapses to a calm baseline near the bottom of the canvas; real signals pop sharp above it, matching the design mockup. Algorithm is identical browser-side and device-side: temporal EMA on incoming bins, asymmetric per-bin EMA floor (slow-up / faster-down so signals don't drag their own floor up), 5-bin spatial smoothing on the rendered trace, floor bias to lift the visible zero above the canvas bottom. Toggleable on both sides: browser via the `f` keypress, device via a `Flat Spectrum` switch in the settings drawer. NVS-persisted on the device so it survives reboots.
- **Screenshot mutex fix** (originally tagged as v0.9.1). The Phase 5.11 screenshot helper used a non-blocking display lock and could capture a partially-rendered frame, visible as a wrapped bottom status bar in the v0.9.0 hero image. Switching to `bsp_display_lock(portMAX_DELAY)` waits for the in-flight LVGL operation to finish before the snapshot starts.
- **Known issue.** The `-30 dBm` / `-130 dBm` axis labels at the left edge of the spectrum are still drawn in flat mode. They are misleading there because the axis is dB-above-floor, not absolute dBm. Will be hidden in a follow-up patch.
### Shipped in v0.9.3 — 2026-05-30 20:47 UTC

- **Hardware-revision boot diagnostics.** New `bsp_info_log()` prints a marker-fenced `=== TAB5 BSP INFO ===` block at boot listing chip revision, PSRAM size, panel/touch IDs (touch probed by I2C, panel inferred), heap, IDF version, and firmware version. Lets users with display or touch issues quickly identify which Tab5 hardware variant they have. Read-only and failure-tolerant - never touches the MIPI-DSI bus, never panics on a NACK. No behavioural change to the panadapter itself.

### Shipped in v0.9.4 — 2026-05-30 22:51 UTC

- **Persistent settings across firmware updates.** WiFi credentials, dB sliders, EMA alpha, IQ flag, last VFO, and flat-mode toggle now live in a dedicated `user_nvs` partition at offset 0x810000, well beyond the application image. Updates via web.esphome.io that use the standard (non-erase) write path preserve everything - flash the new firmware, the device comes back up with your settings intact. Root cause was `merge_bin --format raw` padding inter-segment gaps with 0xFF, including the default NVS partition at 0x9000-0xF000; the new partition is positioned where merge_bin output can never reach it.
- **DiGi label.** QMX mode 6 (used for FT8, JS8, RTTY via digi soundcard modes) now reads `Mode: DiGi` on the top bar instead of `Mode: FSK`. Touch-snap step (100 Hz) and passband geometry (USB-like) unchanged - cosmetic relabel only.


### Shipped in v0.9.5 — 2026-05-31 12:54 UTC

- **Browser top bar parity with Tab5.** The status row above the spectrum now shows VFO, mode, band, and S-meter (S-units and absolute dBm) updating once per second from `/api/status`. Amber centre marker on both spectrum and waterfall shows where the QMX dial is. Two grey passband edge lines on the spectrum mark the current filter window, mode-aware for USB / LSB / CW / AM / FM / DiGi. A frequency axis below the spectrum shows the centre MHz plus +/-12 and +/-24 kHz tick labels.
- **Responsive single-page layout.** CSS Grid with `100dvh` keeps everything on one screen with no scrolling, on phone portrait through 4K landscape. Spectrum-to-waterfall ratio 1:3. Narrow-screen breakpoint shrinks fonts and hides redundant pill labels. ResizeObserver matches canvas pixel count to the layout so rendering stays sharp at any size. Tap-target flat-mode button replaces the desktop-only `f` keypress (which still works).
- **`/ws` refactor.** The previous URI handler entered an infinite send loop and pinned the only httpd worker for the whole WS session, so `/api/status` requests queued without being served and the browser top bar froze the moment the spectrum stream connected. New architecture: URI handler captures `(server, fd)` on handshake and returns immediately; a dedicated `ws_push_task` runs the 10 fps send loop using `httpd_ws_send_frame_async` with static frame buffers. Status JSON and spectrum stream now coexist cleanly.

### Shipped in v0.9.6 — 2026-05-31 14:41 UTC

- **Hamlib rigctld TCP server on port 4532.** The Tab5 is now a Hamlib network rig adapter. WSJT-X, fldigi, N1MM and any other Hamlib-aware app on the LAN can talk to the QMX through the Tab5 -- frequency tracking, mode and passband control, S-meter reads. Configure your app for rig model "NET rigctl" (model 2) at `<tab5-ip>:4532`. Up to 4 concurrent clients; per-client tasks with 8 KB stacks. Supported commands: `f` `F` `m` `M` `v` `s` `t` `q` plus `\dump_state`, `\chk_vfo`, `\get_powerstat`, `\get_lock_mode`, `\get_vfo`. Unblocked by item 18 in the backlog -- WiFi STA + esp_netif lwIP sockets in place since v0.8.0.
- **CAT setters.** New `cat_set_mode(const char *)` translates Hamlib mode strings (USB / LSB / CW / AM / FM / PKTUSB / PKTLSB / RTTY / FT8 / CWR) to Kenwood mode digits and sends `MDn;`. New `cat_set_passband_hz(uint32_t)` sends `FWnnnn;`. Both share the existing 200 ms TX rate-limit with `cat_set_frequency`.

### Shipped in v0.9.7 — 2026-05-31 17:11 UTC

- DSP cleanup. The Phase 5.8 calibration block ran an insertion sort over 1024 floats every FFT frame to compute a median logged once per second. The calibration value is hard-coded and locked, so the runtime computation served no purpose. Removed; also recovers a 4 KB static buffer.
- Demoted dev-time per-second log lines (dsp Spectrum stats and audio RX stats) to ESP_LOGD. ESP_LOGW drop-warning paths in audio.c unchanged.
- Known issue: waterfall-scroll jumpiness reported during v0.9.6 testing is not fixed in this release. Root cause still under investigation. *(Resolved in v0.9.8.)*

### Shipped in v0.9.8 — 2026-05-31 19:52 UTC

- **Waterfall jump fixed.** Long-standing irregular ~1 Hz waterfall jump (visible since v0.9.5+) eliminated by dropping render task target rate from 30 Hz to 10 Hz. Root cause was an LVGL flush cascade: at 30 Hz target, `render_task` overran every iteration, leaving zero idle gap for LVGL to flush dirty regions; `display_unlock()` then priority-inherited the flush task synchronously, with accumulated dirty regions producing bimodal 47/73 ms flushes. At 10 Hz the ~68 ms idle gap per cycle lets LVGL flush small rects between iterations; unlock cost stabilises at ~26 ms, no visible jump. This is a workaround, not a deep fix - raising the rate again would bring the cascade back. Full diagnostic narrative in `release-notes/v0.9.8.md`.

### Shipped in v0.9.9 — 2026-05-31 22:10 UTC
Persistence + polish pass. Five quality-of-life features touching settings, touch-tuning, the waterfall, and the bottom status bar.
- **Last-VFO restore at boot.** Tab5 displays the last-known QMX frequency immediately on startup, eliminating the placeholder shown during the 1-2 second wait for the first CAT FA reply. Display-only - the QMX remains source of truth and overrides on first CAT poll.
- **Configurable CW sidetone pitch.** Touch-to-tune in CW / CW-R now offsets the dial by the configured sidetone frequency (default 700 Hz, range 400-1000 Hz in 50 Hz steps) so touched audio peaks land at the chosen pitch rather than zero-beat. Pitch is set in the settings drawer and persists across reboots.
- **Waterfall colour maps.** Four maps available: Thermal (original), Viridis, Turbo, and Grayscale. Switch instantly via a dropdown in the settings drawer. Selection persists across reboots.
- **Snap-to-strongest-bin on touch.** Touch-to-tune now searches +/-700 Hz around the touched position for the strongest spectrum bin and snaps to it (only when the peak exceeds local mean by >3 dB, so touches on empty noise floor still work as before).
- **Bottom-bar polish.** 3-zone layout: battery icon + percentage on the left, UTC clock (HH:MM:SS) in the center, WiFi symbol + SSID + RSSI + IP on the right. Bar height bumped from 30 to 36 px for comfortable icon rendering.
- **Drawer scrolling.** Settings drawer is now vertically scrollable to accommodate the new CW Pitch and Colour Map sections.

### Shipped in v0.9.9.1 — 2026-06-01 16:09 UTC
Trivial-debt cleanup pass. No new features.
- **Dynamic firmware version in boot log.** `bsp_info` no longer prints a stale hardcoded version string; uses `esp_app_get_description()->version` which the build system populates from `git describe`. Eliminates manual drift across releases.
- **Hide dBm axis labels in flat mode.** Carryover from v0.9.2. In flat mode the axis is dB-above-floor and the absolute `-30 dBm` / `-130 dBm` corner labels were misleading. Now hidden when flat mode is active.
- **Mojibake cleanup.** 14 instances of em-dash corruption (`â€"`, `Ã¢â‚¬â€`) removed from `main.c` and `wifi_config.c`. Replaced with ASCII `-` to be robust against future re-encoding round-trips.
- **README.** Removed stale "Network CAT bridge" entry from the longer-term roadmap (shipped in v0.9.6).

### Shipped in v0.10.0-beta1 — 2026-06-05 10:54 UTC

- **Onboard FT8 RX decoder.** Switch to a dedicated FT8 view from the settings drawer; the Tab5 decodes 15-second slots in real time on the ESP32-P4 using vendored [`ft8_lib`](https://github.com/kgoba/ft8_lib). Decode list with callsign, message, DXCC country, distance, bearing, SNR, and heard count. Operator identity (callsign + Maidenhead grid) configured via a new Identity modal in the drawer; persisted to NVS. See the [Onboard FT8](#onboard-ft8) section above for details.
- **FT8 view stability.** Pre-allocated row pool of 20 LVGL row containers with shared `lv_style_t` objects, refreshed in place via dirty-tracked `lv_label_set_text`. Eliminates the long-session reboot caused by `lv_obj_clean` + `lv_obj_create` cycling that fragmented internal heap and left stale draw queue entries.
- **Per-unit IF calibration trim.** New slider in the settings drawer (+/-200 Hz, 10 Hz steps, persisted to NVS) compensates for QMX local oscillator variance that shifts the 12 kHz IF baseband injection. Centralised the bin shift math in `ui_get_if_bin_shift()` so both spectrum and waterfall apply the same offset.
- **Beta status.** This is a public beta release. Stability across multi-hour FT8 sessions is not yet fully soaked. Please open an [issue](https://github.com/SteffenLav/qmx-panadapter/issues) if you see reboots or unexpected behaviour.

### Shipped in v0.10.0-beta2 — 2026-06-05 14:29 UTC

Hotfix on top of beta1. Opening the WiFi modal from the settings drawer in FT8 mode caused a reboot under specific timing. Root cause (only fully understood in beta3) was LVGL pool exhaustion under the FT8 row pool footprint. As a band-aid, `MAX_ROWS` reduced from 20 to 12. Reported by Ken (KF0AYY).

### Shipped in v0.10.0-beta3 — 2026-06-05 19:19 UTC

Real root-cause fix replacing the beta2 band-aid. LVGL's builtin allocator uses a static `.bss` array sized by `CONFIG_LV_MEM_SIZE_KILOBYTES` (default 64 KB); *all* widget allocations come from this pool, **not** the heap measured by `heap_caps_get_free_size`. At 64 KB the pool could not fit main UI + WiFi modal + identity modal + drawer + 20-row FT8 pool (about 110 KB cumulative).

- **LVGL pool moved to PSRAM and doubled to 128 KB.** Done by injecting `LV_ATTRIBUTE_LARGE_RAM_ARRAY=EXT_RAM_BSS_ATTR` through `idf_build_set_property()` (the conventional `add_compile_definitions()` does *not* propagate into managed components in this version of ESP-IDF). Internal heap actually *increased* by about 64 KB at boot as a side effect, since the static array's footprint moved out of internal SRAM entirely.
- **`MAX_ROWS` restored to 20.** Busy 20 m FT8 slots regularly produce 18-25 distinct decodes; the beta2 band-aid was truncating them. (Bumped again to 40 in v0.15.2.)
- **WiFi and identity modals + drawer pre-built at boot.** Eliminates first-tap stutter and removes the runtime allocation path that caused the beta1 crash.

Validated live on 20 m FT8 across 25+ consecutive slots with drawer + modal interactions mid-FT8 and no reboots; heap stable at 101-104 KB throughout.

### Shipped in v0.10.1 — 2026-06-06 19:46 UTC

- **Memory channels v2.** 32 NVS-persisted slots in a 4×8 scrollable grid. Tap to recall (CAT frequency + mode), long-press empty to save current VFO + label, long-press occupied to edit label or delete. Bottom-bar memory indicator shows active channel. Auto-clears on any VFO change. 200 ms modal-dismiss grace period prevents touch-bleed to waterfall.
- **FT8 decode colour coding.** RED = own callsign (priority), GREEN = "CQ " prefix, WHITE = other. Colours on callsign + message labels only.
- **`cat_get_mode_str()` helper.** Returns cached Kenwood mode digit as readable string (e.g. "USB", "CW", "DiGi").

### Shipped in v0.10.2 — 2026-06-06 20:39 UTC

- **IQ Balance setting now persistent.** Toggle state is restored from NVS on every boot/flash/power-cycle, no longer defaults to OFF.
- **Memory modal: keyboard dismiss on cancel.** Keyboard hidden automatically when cancel button pressed during label edit/delete.

### Shipped in v0.10.3 — 2026-06-06 23:16 UTC

- **CW mode frequency display.** Added 640 Hz LO offset correction for accurate dial alignment in CW mode.

### Shipped in v0.11.0 — 2026-06-07 15:51 UTC

- **Pinch-zoom and two-finger pan.** Pinch zooms the spectrum and waterfall from x1.0 (full 48 kHz view) up to x24.0. Two-finger drag pans the zoomed window. Double-tap resets zoom and pan to x1.0/centre. Zoom persisted to NVS.
- **Zoom indicator.** Top bar shows "Zoom: x1.0" in dim grey at full view, amber at any zoom level.
- **Frequency axis labels zoom-aware.** Tick labels update in real time as you zoom and pan. Resolution increases to Hz precision when the visible span is below 10 kHz.
- **Passband indicator lines zoom-aware.** Grey filter-width lines follow zoom and pan correctly.
- **Floating frequency tooltip.** Cyan label above the finger shows the target frequency in real time while dragging to tune.
- **Cyan cursor in waterfall.** Tune-cursor line extends across the waterfall as well as the spectrum.
- **CW LO offset read from QMX via CAT.** Read at connect time via `MMCW|CW offset;` and applied to bin shift math automatically.
- **CW trim slider.** ±100 Hz, 5 Hz steps, CW mode only, default −60 Hz. Persisted to NVS.
- **CW touch-to-tune corrected.** Tapping a signal tunes the dial to that signal's RF frequency in all modes.
- **Tap-to-tune precision at zoom.** Snap-to-peak disabled when zoom > x1.5; snap radius scales with zoom at lower zoom levels.

### Shipped in v0.11.1 — 2026-06-07 21:40 UTC

- **Top-bar quick-access control strip (Tab5).** Tap any label in the top bar to open a popup selector. Band popup reads all configured bands dynamically from the QMX at connect time. Mode popup switches USB/LSB/CW/DiGi. BW popup selects CW filter width (50–500 Hz) — CW mode only. Zoom popup selects ×1/×2/×4/×8/×16/×24 presets with pan reset to centre.

### Shipped in v0.11.2 — 2026-06-08 07:25 UTC

- **ST7121 display compatibility.** Tab5 units shipped after ~April 28, 2026 use an ST7121 display controller instead of ST7123, causing a blank screen with previous firmware. Auto-detects at boot via touch controller I2C firmware version (FW=1 → ST7121, FW=3 → ST7123). One merged binary works on both hardware versions.

### Shipped in v0.11.3 — 2026-06-08 13:00 UTC

- **Browser interactive controls.** Band, Mode, BW, and Zoom dropdown pills in the browser top bar mirror the Tab5 top-bar dropdowns. Commands sent via new `POST /api/cmd` endpoint.
- **Browser click/drag to tune.** Click or drag the spectrum or waterfall to tune the QMX. Cyan cursor with live frequency readout; mode-aware step rounding; commits on release.
- **Browser zoom + pan sync.** Spectrum and waterfall render the same zoomed window as the Tab5; frequency axis labels track the visible span.
- **Browser passband marker corrected.** CW passband symmetric around VFO centre; mode-default widths used when CAT has not yet reported BW.
- **Band memory (Tab5 + browser).** Switching bands returns to the last-used frequency on that band for the session.
- **`/api/status` extended.** Added `zoom`, `pan_bins`, `cw_pitch_hz`, `if_cal_hz`, `bands[]`.

### Shipped in v0.12.0 — 2026-06-08 22:04 UTC ⚠️ experimental TX — read the warning at the top

The long-planned manual FT8 TX path. **Read the [development warning](#️-development-firmware--ft8-transmit-is-experimental) before transmitting.**

- **Manual FT8 TX via CAT `TA;`.** Tap-and-hold a row in the decode list to reply to a heard station, or tap Call CQ to originate a call. A confirmation modal shows the exact message that will go on air, the audio frequency, and the target slot parity before anything is armed. The QMX does DDS synthesis and envelope shaping; the Tab5 only sends tone-frequency commands. No PC audio path required.
- **EVEN/ODD slot parity.** The slot countdown in the left pane now shows the current parity (EVEN in blue, ODD in amber). Reply parity is set automatically (opposite of the slot you heard the target in). CQ parity is user-selectable via TX: EVEN / TX: ODD buttons; default is any slot.
- **Auto-find clear audio slot for CQ.** Scans the current heard-station table for occupied 50 Hz bins and picks the nearest unoccupied slot to 1500 Hz.
- **Touch-and-hold row selection with scroll lock.** Finger-down for ≥ 400 ms enters selection mode; the row highlights and the list scroll locks so dragging the finger moves the highlight rather than scrolling the list. Lift confirms. A quick swipe still scrolls freely.
- **TX state indicator.** Left pane shows armed / transmitting status with slot parity, countdown, and tap-to-cancel/abort.

### Shipped in v0.13.0 — 2026-06-09 13:00 UTC

- **Auto search-and-pounce QSO state machine.** Touch-and-hold a CQ row and tap **Auto Pounce** (new button in the TX modal alongside **Transmit**). The engine arms TX1 and drives the full exchange automatically: TX1 (`<their_call> <my_call> <my_grid>`) → wait for their signal report → TX2 (`<their_call> <my_call> R<report>`) → wait for RR73/73 → TX3 (`<their_call> <my_call> 73`) → DONE. Each transition is triggered by scanning the decode list for the target callsign in the current slot. Timeout after 2 consecutive missed slots in any WAIT state.
- **Auto-Pounce button in TX modal.** The confirmation modal now offers both **Transmit** (fire once, manual) and **Auto Pounce** (hand over to the state machine) for REPLY-kind requests.
- **Persistent FT8 status bar.** Left pane shows a permanent status line below the slot countdown — what the FT8 process is doing at all times: capturing, decoding, TX armed/active, QSO state, or timeout. Written by the FT8 task; read by the LVGL 1 Hz timer via a mutex-protected string.

### Shipped in v0.13.1 — 2026-06-09 20:24 UTC

- **ST7121 touch controller support.** Tab5 units shipped after ~April 2026 carry an ST7121 touch chip (I2C 0x55, firmware version 1). Previous firmware entered a panic-reboot loop on these units because ST7121 NACKs two optional register reads that the driver treated as fatal. Fixed in the forked touch component: only `FW_VERSION_REG (0x0000)` is mandatory; the other reads are silently skipped. Also adds a `max_touches > 10` bounds clamp against a garbage register read. Both ST7121 and ST7123 now boot cleanly from a single merged binary.
- **I2C speed fix for ST7121.** ST7121 touch does not respond reliably at 400 kHz. Touch initialisation now always uses 100 kHz regardless of the system I2C clock setting.
- **Ping-pong dual-buffer decode.** A second PSRAM audio buffer and a dedicated decode task run in parallel: while slot N is being captured (15 s), slot N−1 is being decoded (~4 s). Every single slot is decoded — TX parity no longer causes a slot to be dropped. Previously, the slot immediately after a TX slot was silently skipped.
- **FT8 slot-skip fix.** `wait_for_slot_boundary` now tracks the previous slot start and returns as soon as any strictly-later slot boundary is seen, with no fixed arrival window. Eliminates the 30 s double-skip that occurred when a TX slot ended slightly past the boundary.

### Shipped in v0.14.0 — 2026-06-09 22:23 UTC

- **CQ loop mode.** Tap **Call CQ** — no confirmation modal. The engine picks the nearest unoccupied audio slot near 1500 Hz, arms immediately, and re-arms automatically after every TX slot, continuing to CQ every 30 s on the same slot parity until a station answers or you tap Cancel. The opposite-parity slot is always decoded so any reply triggers the automatic exchange.
- **CQ reply detection.** While in CQ loop mode, `ft8_qso_advance` scans every RX decode for any station sending `<my_call> <their_call> <report>`. Best-SNR caller is selected if multiple stations answer simultaneously. The CQ disarms and the reply TX is armed immediately without operator intervention.
- **SNR-sorted decode list.** CQ rows always appear at the top, sorted strongest-first; all other rows follow sorted by SNR descending. Replaces the previous by-UTC sort, making it much easier to pick the best DX to work.
- **E/O slot parity column.** First column in every decoded row shows **E** (blue, EVEN slot :00/:30) or **O** (amber, ODD slot :15/:45). Immediately visible which slot a decode came from, so you know which slot to transmit on when replying manually.
- **CQ timing fix.** `ft8_qso_on_tx_complete()` re-arms the CQ immediately after `ft8_tx_run()` returns (~T+12.7 s) rather than waiting for the decode task at T+19 s — the slot-boundary check at T+30 s now always finds the CQ armed and fires without missing a slot.

### Shipped in v0.15.0 — 2026-06-10 15:26 UTC

- **FT8 CQ-run mode.** Calling CQ is now a full auto QSO engine, not just a repeating call. The moment a station answers your CQ, the engine stops CQing, sends a signal report, runs the exchange (report → RR73 → done), then automatically resumes calling CQ for the next contact. Best-SNR caller is picked if multiple stations answer in the same slot. See [Calling CQ — CQ-run mode](#calling-cq--cq-run-mode).
- **Patient retry.** At every step — CQ cadence or mid-exchange — the current message is re-sent for up to 4 consecutive slots if the other station doesn't respond, instead of going quiet after one transmission. CQ-originated QSOs that time out mid-exchange resume CQ on the same frequency rather than dropping it; search-and-pounce QSOs go to a sticky timeout (orange status, tap to clear).
- **CQ-row filtering.** While a CQ-run session is active, other stations' `CQ` rows are hidden from the decode list so replies addressed to you stand out.
- **Auto Pounce documented.** The TX confirmation modal's **Auto Pounce** button (search-and-pounce QSO automation, shipped v0.13.0) now has usage docs — see [Replying to a station](#replying-to-a-station).
- **WiFi boot-loop fix.** Units with newer Tab5/ESP32-C6 WiFi co-processor firmware were rebooting endlessly a couple of seconds after boot — the GUI rendered fully every time, so this was never a display/touch issue despite earlier attempts to fix it as one. A serial log pinned the real cause: newer ESP-Hosted/C6 firmware auto-creates the default WiFi STA network interface and its event handlers once the C6 link comes up; the app then created a second one, so a single STA-start event ran the netif-start handler twice and the second `netif_add()` tripped an assertion, panicking the chip. Fixed by checking for an existing default STA interface before creating one, and by not starting WiFi at all on units with no saved credentials.

### Shipped in v0.15.1 — 2026-06-10 22:00 UTC

- **FT8 capture-window drift fix.** On FT8, decoding would gradually degrade and stop entirely after roughly 3 minutes — candidate count stayed high (~140/slot) but decoded count dropped to 0, even with strong signals on the air. A mode-bounce (FT8 → Panadapter → FT8) instantly restored decoding, for another ~3 minutes. Root cause: each capture waited for a fixed 180000-sample buffer (nominally 15.000 s @ 12 kHz), but the QMX's USB audio clock isn't bit-exact 48 kHz, so each capture took a hair over 15 s — the window slid later by ~0.2-0.4 s every slot until the FT8 signal fell outside the decoder's time-search window. Fixed by capping each capture at the next UTC slot boundary (zero-padding any shortfall), so the window stays anchored to the FT8 grid indefinitely. Field-tested: 20-30 decodes/slot continuously, no more die-off. Full root-cause writeup: [FT8 capture window drift](#ft8-capture-window-drift-resolved-in-v0151) under Quirks and trade-offs.
- **FT8 decode list live view.** The decode list now shows who's on frequency *now*, not a growing history: stations not re-decoded within 60 seconds drop off the list automatically, even while the band is quiet. "Heard: N" became "Active: N".

### Shipped in v0.15.2 — 2026-06-11 20:38 UTC

- **FT8 decode list bumped to 40 rows.** `MAX_ROWS` 20 → 40, with `CONFIG_LV_MEM_SIZE_KILOBYTES` doubled to 256 KB to fit the larger pre-allocated row pool. Validated stable on-device with the ping-pong dual-buffer decode (a busy band can now show twice as many simultaneous decodes without truncation).
- **Display brightness slider.** New "Display" section at the top of the settings drawer, above the waterfall colour map. Range 10-100%, persisted to NVS, applied on boot.
- **Persistent UI mode.** The panadapter now remembers whether you left it in Panadapter or FT8 mode and boots back into the same mode after a reflash or power cycle.

### Shipped in v0.15.3 — 2026-06-12 14:16 UTC

- **Top-bar Band/Mode/BW labels now refresh promptly.** The Band label could get stuck showing "Band: ---" forever if the very first `FA` response after link-up arrived during a UI-init race. `ui_refresh_band_label()` is now called unconditionally on every CAT `FA` poll (cheap, no side effects), and a one-shot `FA;`/`MD;`/`FW;` warmup round-trip right after `Q9 1;` link-up populates the top bar within ~1 second instead of waiting 7-10s for the CW-offset query and band-table scan to finish.
- **Tap-to-enter frequency keypad.** The top-bar "Freq:" label is now a button: tapping it opens a centered phone-style keypad. Type a number, then tap **MHz** or **kHz** to convert it to Hz (e.g. `1.5` + MHz -> `1.500.000 Hz`; `200.45` + kHz -> `200.450 Hz`), or type a plain Hz value directly. **Enter** sends it to the QMX via CAT and updates the display immediately; **Cancel** or tapping outside the popup closes it without changes.
- **Battery voltage shown alongside charge %.** The bottom-left battery indicator now reads e.g. "🔋 85% (8.1V)".
- **Firmware version in the bottom bar.** The running firmware's `git describe` version (e.g. `v0.15.3`) is now shown centered between the battery indicator and the UTC clock.
- **RR73 no longer mis-parsed as a Maidenhead grid square.** `RR73` syntactically matches the AA00-RR99 grid pattern (R is a valid Maidenhead field letter), so it was being recorded as the sending station's grid square, throwing off distance/bearing. It's now explicitly excluded.
- **QMX RTC time sync for no-WiFi (POTA) FT8 operation.** On SNTP sync, the Tab5 now pushes UTC time-of-day to the QMX's onboard RTC (`TM` CAT command) and persists the last-known UTC date to NVS. If SNTP is unavailable at boot (no WiFi), FT8 slot timing falls back to the QMX RTC time-of-day combined with the last-known date — accurate enough for 15-second slot alignment even if the date itself is stale. The FT8 task now waits indefinitely (with a periodic status update) for the QMX USB handshake instead of giving up after a fixed timeout, since persistent FT8 mode may restore before the radio is powered on.
- **Screenshot capture simplified.** Removed the hidden 80x80 top-left long-press UART screenshot dump; `screenshot_capture_rgb565()` (used by the web UI) remains the only capture path.

### Shipped in v0.15.5 — 2026-06-12 19:38 UTC

- **Memory buttons get a frequency/mode picker.** Long-pressing a memory slot now opens the frequency keypad (pre-filled with the slot's — or current — frequency and mode) before the naming keyboard, so both can be confirmed or edited together. The frequency keypad gained a row of DiGi/USB/LSB/CW mode buttons (dim-highlighted to show the active mode) and is 40% wider; opening it from the top bar pre-fills the QMX's current frequency and mode instead of a blank field. Memory buttons now show the channel name (large, centered) on the first line and mode + frequency (e.g. "USB  14.074.000 Hz", dimmed) on the second.
- **CAT mode-set-on-Enter fix.** Selecting a mode in the frequency keypad and pressing Enter previously failed to change the QMX mode — `cat_set_frequency()` and `cat_set_mode()` share a 200 ms CAT TX rate-limiter, so the mode command sent immediately after the frequency command was silently dropped. Fixed with a short delay between the two CAT writes.
- **Flat-spectrum floor reset on QMX power cycle.** With the QMX powered off and back on while the USB cable stays connected (no USB re-enumeration), the Flat Spectrum floor went stale and the display pegged at full-scale green until toggling Flat Spectrum off/on. `audio.c` now detects the silence/resume gap in the UAC audio stream directly and re-seeds the floor as soon as real samples resume — no cable unplug or mode toggle needed.
- **S-meter fixed to track the actual VFO signal.** The S-meter was pegged around S6 almost continuously, even on a quiet band between FT8 cycles, because its peak-detection window was centered on the raw FFT's DC bin (bin 0) — dominated by constant DC/LO leakage — rather than the VFO, which sits at the +12 kHz IF offset. `dsp_get_peak_dbm_around_vfo()` now takes the IF-shifted VFO bin as its center, so the S-meter (and the web UI's `signal_dbm` field) reflects real signal strength.

### Shipped in v0.15.6 — 2026-06-12 21:29 UTC

- **S-meter redesigned as a visual bar scale.** The top-bar "Signal: SX+Y" text label is replaced with a tick-labeled scale (S1, 3, 5, 7, 9, +10, +20) with small tick marks and a moving green bar beneath it, scaled 0–68 to match the existing S-unit mapping (6 dB/S-unit below S9, 1 dB/unit above, capped at +20). Tick labels use `montserrat_22` and are center-aligned over their tick marks. The freq label and zoom label were nudged to make room (`CENTER+30` / `RIGHT_MID-70`).

### Shipped in v0.15.7 — 2026-06-13 07:35 UTC

- **FT8 frequency preset picker.** The frequency shown under "MODE: FT8" is now a button reading "Preset: 14.074 MHz" — tap it to open a popup listing the conventional FT8 dial frequencies (160m through 6m) for every band the connected QMX actually supports, and tap one to retune instantly. The touch target covers the full label and extends downward for an easy hit. Fixed a conflict where this tap could land on the top-bar Band dropdown instead — both popups now check the current UI mode before opening.
- **FT8 slot countdown progress bar.** A small bar next to the EVEN/ODD slot countdown fills down over the 15-second slot, colour-matched to the parity (blue/amber), so you can see at a glance how much of the slot remains without reading the number.
- **FT8 status text enlarged.** The persistent status line under "Call CQ" (capturing/decoding/TX/QSO state) is now a size larger and easier to read at a glance.
- **Battery icon colour-coded.** The battery glyph in the bottom bar is pale green when full, pale yellow around half charge, and blinks pale red below 30% — the percentage/voltage text stays its normal grey.
- **Zoom indicator always coloured.** "Zoom: x1.0" in the top bar is now purple/magenta at all zoom levels (previously greyed out at x1.0, which made it look disabled).
- **Snappier frequency sync.** The top-bar Freq label now updates more promptly in step with the QMX VFO.
- **Fixed tofu/square glyphs in FT8 status text.** A handful of FT8 status strings ("Waiting for QMX...", QSO state messages) used an em-dash character not present in the bundled font, which rendered as a square. Replaced with a plain hyphen.
- **S-meter no longer freezes during FT8 capture.** The v0.15.5 fix kept the S-meter updating while FT8 mode was idle between captures, but per the "no slot-skip" design (v0.15.0) `s_ft8_active` is true almost continuously once FT8 is running, so that idle-branch refresh rarely got a chance to run — the S-meter would freeze the moment "RX: Capturing" appeared. The DC-blocker/window/FFT/dB/publish pipeline was factored into a shared `compute_and_publish_spectrum()` helper, now also invoked every ~10 iterations (~213 ms) from inside the active-capture branch, using the raw (un-mixed) I/Q samples so the spectrum stays aligned with the IF-shifted VFO bin the S-meter reads.

### Shipped in v0.15.8 — 2026-06-13 11:12 UTC

- **Zoom-FFT passband centering.** At zoom > x1, the screen now centers on the **passband (bw)**, not the dial/VFO frequency — important for USB/LSB where the passband sits well off to one side of the VFO. The amber VFO cursor and the grey passband-edge lines are repositioned to match, and re-center automatically when the QMX reports a new mode or filter width via CAT (previously this only happened on a zoom change).
- **Per-zoom-level waterfall floor, restricted to the passband.** The waterfall's auto-tracking noise-floor (median) is now recalculated at every zoom level, including x1, and sampled only from bins inside the passband — bins outside the passband run noticeably darker and were skewing the floor, hiding dim in-band signals (e.g. POTA stations in sunlight).
- **Zoom-FFT now engages on boot.** A persisted zoom level > x1 previously came back up as plain magnification (no extra resolution) after a power cycle, because `ui_init()` applies the saved zoom before the DSP zoom-FFT config exists. The zoom is now re-applied after `dsp_init()`, so saved zoom levels get full zoom-FFT resolution from first boot.
- **Smoother zoom-FFT spectrum/waterfall.** Added light EMA smoothing (alpha 0.6) across successive zoom-FFT frames — at high decimation each frame covers many more raw samples, so the display used to visibly jump between updates, especially noticeable at the lower effective fps of high zoom.
- **Fixed an LVGL freeze on QMX power-up.** The passband re-centering above is driven by CAT mode/filter-width updates, which arrive on the CAT task; an early version of this called LVGL APIs directly from that task without the display lock, freezing the Tab5 when the QMX reported its mode after powering up. Fixed by separating the non-LVGL recompute (pan offset + DSP zoom reconfiguration) from the LVGL label update.
- **Removed the bottom-bar memory-channel indicator.** Recalling a memory channel no longer shows a persistent "[M02] ..." label in the bottom bar.
- **Fixed memory recall not changing mode.** `cell_tap_cb()` sent `cat_set_frequency()` then `cat_set_mode()` back-to-back; both share the 200 ms CAT TX rate-limiter, so the mode command was silently dropped and only the frequency changed. The mode command is now sent via a short one-shot timer after the frequency write's rate-limit window.

### Shipped in v0.15.9 — 2026-06-13 15:34 UTC

- **Gesture-based navigation replaces the burger button.** The settings drawer, Panadapter/FT8 mode toggle, and memory-channel modal are now all opened by edge swipes instead of dedicated buttons, freeing up top-bar space and removing tune deadzones. A right-edge swipe (or a tap on the right-edge grip handle) opens the settings drawer; swiping right on the spectrum/waterfall or the open drawer closes it. A left-edge swipe right toggles between Panadapter and FT8. A bottom-edge swipe up opens the memory-channel modal, which now slides up/down instead of using a Close button (swipe down to dismiss). See the new [Gestures](#gestures) section for the full list.
- **Breathing edge-swipe handles.** The slim grip handles on the right, left, and bottom screen edges now slowly pulse opacity (in and out, ~1.4 s cycle) so they're discoverable without being visually intrusive.
- **Snap-to-grid live tune cursor.** While dragging on the spectrum/waterfall to tune, the cyan cursor and its frequency tooltip now jump between fixed grid points (e.g. ...200/300/400 Hz) instead of tracking the raw touch position — so you can see exactly which frequency will be tuned on release, before releasing. The grid is anchored to absolute frequency, not to the touch start position.
- **Mode-aware snap steps updated.** USB/LSB now snap to 250 Hz (was 500 Hz) and FT8/digi/RTTY now snap to 500 Hz (was 100 Hz), for both the live drag cursor and the on-release tune.
- **Fixed zoom>x1 overlay desync after retuning.** At zoom > x1, tuning to a new frequency (e.g. via touch-drag) left the passband-edge lines, VFO cursor, and frequency-axis labels positioned as if pan were reset to zero, while the spectrum/waterfall correctly re-centered on the new passband — the overlays would appear shifted to the right relative to the signal. `ui_update_frequency()` now re-derives the passband-centered pan after every frequency change.
- **Top-bar / spectrum colour matching.** The spectrum's passband-edge lines now match the BW label's colour, and the VFO/center cursor line now matches the Freq label's colour. The translucent passband-tint band (drawn behind the spectrum curve) uses the same colour at ~25% opacity.

### Shipped in v0.15.10 — 2026-06-13 22:01 UTC

- **Selectable SSB filter bandwidth (USB/LSB).** The BW dropdown now offers 2.5 / 2.7 / 2.9 / 3.2 kHz in USB and LSB (previously fixed at 2.7 kHz). The QMX exposes the SSB RX filter through its Menu Manager as two coupled items — a committed `Filter RX` (what shows in the radio menu and persists) and a live `Bandwidth` — and the Kenwood `FW;` poll re-asserts a stale width whenever it reads the filter back. The Tab5 now writes both items together and drops `FW;` from the poll while an SSB width is pinned, so a change applies immediately, sticks, and is reflected in the QMX menu. The old mode-bounce hack (which flashed CW/50 Hz on the top bar) is gone.
- **Smooth, TX-aware FT8 slot countdown bar.** The 15 s slot bar now glides continuously to zero (sub-second tick) instead of stepping once per second, and turns **red** while a TX burst is on the air (otherwise the EVEN/ODD slot colour).
- **Editable CQ message presets.** Long-press the FT8 **Call CQ** button to open a preset editor: three message fields with radio buttons (check the active one), an on-screen keyboard, and a `+ <call> <grid>` quick-insert that appends your identity. The Call CQ button label shows the selected message, and a short tap transmits it. Standard CQ constructions (`CQ DX OZ1LAV JO65FR`, `CQ POTA …`) and ≤13-char free text both encode via the general ft8_lib encoder. Presets persist to NVS.
- **Frequency keypad rework.** The top-bar `Freq:` keypad now opens with an empty field (type the new dial frequency from scratch); the Memory channel editor still pre-fills the stored value. The old MHz/kHz unit keys are replaced by a **10 Key / Phone** layout toggle (swap the digit grid between phone and calculator arrangements) and a **Clear** key. The DiGi/USB/LSB/CW mode row now appears only in the Memory editor — the top-bar keypad relies on the top-bar mode selector.
- **Instant settings reads.** `settings_load_all()` now returns the live staged state instead of re-reading NVS, so a value is reflected immediately after it's set rather than lagging the debounced flash flush (fixes the Call CQ label not updating right after Save).

### Shipped in v0.15.11 — 2026-06-14 07:01 UTC

- **On-device diagnostic logging.** A **Diagnostic log** switch on the top row of the settings drawer (kept visible in FT8 mode too) captures all firmware log output — plus per-line CAT request/response traffic — into a 512 KB in-RAM ring, with a self-identifying header (Tab5 + QMX firmware versions, MAC/serial, chip rev, reset reason, uptime, heap, callsign/grid, WiFi + QMX connection state). Download it over WiFi at `http://<tab5-ip>/api/log` (or the "Diag log ↓" link in the web UI), or capture it over USB serial with `tools/capture_serial_log.ps1` (no WiFi needed). The CAT poll logging is de-duplicated (identical FA/MD/FW responses dropped, a heartbeat every 10 s) so the ring holds a whole session instead of ~70 s. See the [Quick start](#quick-start--get-it-working-in-5-minutes).
- **QMX firmware version readout.** The Tab5 now queries the QMX firmware version via the `VN;` CAT command at link-up (e.g. `1_03_002QMX`) and surfaces it in the boot log, the diagnostic log header, and the web `/api/status` JSON (`qmx_fw`). (`ID;` only returns the emulated Kenwood model.)
- **README Quick start.** A new top-of-file Quick start: cable/data-cable gotchas, one-finger edge-swipe navigation and top-bar taps, required settings, what works without the QMX connected, and how to send a diagnostic log.

### Shipped in v0.15.12 — 2026-06-14 14:38 UTC

- **Sticky Panadapter/FT8 settings.** Switching to FT8 mode now remembers the Panadapter's band/mode/bandwidth/frequency/zoom and restores FT8's own last-used settings (or forces DiGi on first entry); switching back to Panadapter restores exactly what was left there. Frequency, mode, and filter-width writes are staged through `cat_set_frequency()`/`cat_set_mode()`/`cat_request_ssb_bandwidth()` on a short timer so the QMX has time to settle between writes.
- **FT8 "Preset: xx.xxx MHz" swipe-down.** Swiping down from the top edge anywhere over the FT8 frequency preset label now opens the frequency dropdown, matching the Panadapter top-bar gesture. (The touch target is a screen-level overlay shown/hidden with the FT8 view, sized to win against the Band/Mode top-bar hit zones that previously claimed top-edge touches.)
- **UI colour theme consolidation** (`ui/ui_theme.h`). Collapsed the "9 blues" of near-duplicate accent colours into a shared `UI_COLOR_PRIMARY`/`UI_COLOR_PRIMARY_BORDER` token, applied across the CQ preset editor, identity (callsign/grid) modal, memory channel modal, FT8 TX confirmation modal, and WiFi credentials modal. Shared helpers also standardise textarea/keyboard styling and add a blinking line-cursor on the focused field (only one field at a time).
- **iPad-style keyboard shift cycle.** On-screen keyboards (CQ presets, identity, memory labels, WiFi password) now cycle abc → Abc → ABC on the shift key, shown via the shift key's own label, and use a larger montserrat_28 font for better readability.
- **WiFi password show/hide.** The WiFi credentials modal gained an eye-icon button to toggle the password field between masked and plain text.
- **Memory channel grid readability.** Memory modal cells are taller (64px) with larger labels (montserrat_22/20) for easier reading and tapping.
- **Frequency keypad decimal handling.** Each `MHz.kHz.Hz` block is now capped at 3 digits and zero-filled on the right, so e.g. typing `1.5` gives 1.500 MHz (not 1.005 MHz) — digits land in the most-significant position of whichever block you're typing, matching how people actually read off a dial frequency. The popup overlay is darker (70% vs 50%), and the Cancel/Save buttons (renamed from "Enter") now use the shared danger/success colours with a visible border.
- **Operator signature watermark.** A faint, vertical "Stef OZ1LAV" reads bottom-to-top near the bottom-right corner of the screen on every screen, drawn last (on top of the waterfall/bottom bar so it's actually visible) and non-clickable so it never intercepts the edge-swipe gestures beneath it.
- **Frequency-axis polish.** A thin separator line now marks where the frequency-axis band meets the waterfall (matching the spectrum's dB grid-line colour), and the MHz tick labels are nudged up 3px for better alignment.

### Shipped in v0.15.13 — 2026-06-14 20:44 UTC

- **FT8 decode fix — both time slots now decode.** On a busy band the decode list used to fill with stations from only one 15-second slot at a time (all-even or all-odd), flip back and forth, and periodically empty — so you missed roughly half of every exchange. Root cause: the per-signal SNR estimate recomputed the slot-wide noise floor (a power average over the decoder's entire waterfall) **for every decoded message**, so a busy slot spent 9–18 s — longer than the 15-second slot itself — just re-deriving the same number. That overran the slot and corrupted the **next** slot's audio capture, which is why it alternated. The noise floor is now computed **once per slot** and shared across all messages, cutting per-slot decode time from ~9–18 s to ~1–2 s. Both slots now decode cleanly and the total number of decodes roughly doubled. The capture pipeline was also hardened so a slow decode can never corrupt a capture again: a small pool of capture buffers with an in-use guard, plus a per-slot decode time budget as a safety net.
- **Dynamic per-bin waterfall noise floor.** The waterfall now tracks the noise floor per frequency bin with an adaptive black level, so the background stays dark and even across the whole span (instead of a single global threshold that washed out quieter regions) while real signals still stand out.

### Shipped in v0.15.14 — 2026-06-14 21:19 UTC

- **Keyboard fix — the shift key no longer types "Abc".** On the on-screen keyboards (callsign/grid, WiFi password, CQ presets, memory labels), cycling the shift key **abc → Abc → ABC** inserted a literal `Abc` into the field on the middle tap. The pending-shift `Abc` label isn't one of the control-key labels LVGL's built-in keyboard handler recognises, so it typed it. The keyboard helper now fully owns key handling and never lets the shift key reach the text field. Thanks to Michael KZ4LY for the report.

### Shipped in v0.15.15 — 2026-06-15 22:35 UTC

- **CQ-run reply filter modal.** A new "Filter" button on the FT8 screen opens an include/exclude filter editor for the CQ-run auto-reply picker and the live decode list. Two "include" and two "exclude" fields, each independently toggled, are matched against the *whole* decoded message text — not just the callsign — so POTA/SOTA tags, grids, country prefixes, `/P`/`/M` suffixes etc. are all fair game. Each field accepts multiple space- and/or comma-separated terms (e.g. "POTA SOTA" or "JA, VK"), matching if the message contains ANY of them. Also adds standalone "Exclude plain CQ callers" (hide bare `CQ ...` rows, show only replies/exchanges) and "Exclude worked-before" (active as of v0.16.0 once the ADIF log is populated). Settings persist as a single NVS blob.
- **TX power/SWR readout.** After each FT8 TX burst, while still keyed, the radio is queried via `PC;`/`SW;` for instantaneous power output and SWR. The result is shown briefly in the FT8 status line ("Last TX: X.XW SWRx.xx [Ns]").

### Shipped in v0.15.16 — 2026-06-16 18:56 UTC

- **Browser web UI overhaul.** The built-in web panadapter now closely matches the Tab5 display:
  - **Top bar**: Band / Mode / BW / Zoom pills (left), VFO frequency in large amber centered, graphical S-meter (S1–S9+20 tick scale with live bar) between VFO and Flat/fps buttons (right)
  - **Bottom bar**: Battery % + voltage, Tab5 firmware version, UTC live clock (1 s tick from server epoch), WiFi SSID + RSSI, IP address, Diag log download link — equal-spaced flex layout
  - **Frequency axis**: 5 labels (L2 / L1 / centre / R1 / R2) with major tick marks aligned to actual label pixel centres + 3 sub-ticks between each pair
  - **Mouse-wheel tuning** with mode-aware snap: SSB 500 Hz, DiGi 100 Hz, AM/FM 1 kHz, CW 10 Hz
  - **European dot-separated Hz format** everywhere: `14.074.000 Hz`
  - **Optimistic VFO update** on click-to-tune and mouse-wheel (no poll lag)
  - **CW mode amber VFO line** drawn at dial + CW pitch offset (passband centre), matching the spectrum, waterfall and passband backdrop
  - **S-meter** labels S1 and +20 properly centred over end tick marks
- **`/api/status` extended.** New fields: `battery.mv` (millivolts), `flat_mode` (bool), `utc_epoch` (Unix timestamp), `tab5_fw` (firmware version string), `signal_dbm` (peak dBm around IF-shifted VFO bin).
- **WS frame byte[1] = zoom decimation factor.** Tells the browser whether the 1024 bins come from the base spectrum (decim=1) or from the zoom-FFT (decim>1), so residual zoom can be applied correctly.
- **Flasher renamed and fixed.** `tools/flasher/` is now `tools/QMX-Panadapter flasher/` to match the release zip name; `flash.command` had its executable bit restored after it was lost during the folder rename (caused a macOS "no appropriate access privileges" error on double-click).

### Shipped in v0.15.17 — 2026-06-17 14:51 UTC

- **Global Tab5 RTC time sync.** The Tab5's onboard RX8130CE supercap-backed RTC (I2C 0x32, ~30–40 h retention) is now initialised at every boot regardless of operating mode. Priority chain (highest first): (1) QMX/QMX+ clock — treated as potentially GPS-disciplined, always applied and records a 5-minute dominance window; (2) Tab5 RTC — applied immediately at boot before QMX/SNTP are available; (3) SNTP/WiFi — always writes to RTC + NVS, but skips `settimeofday()` when QMX has synced within the last 5 min so a GPS-locked QMX is not overridden; (4) QMX crystal (same code path as GPS, used when offline); (5) manual input for rare POTA sessions without WiFi or QMX clock (`time_sync_set_manual()`). A background task (`time_sync_task`) waits for CAT, queries `TM;` once at connect, then polls every 5 minutes to catch GPS lock events. Two bug fixes baked in: VBLF=0 alone is insufficient — uninitialised RTC chips have VBLF=0 but garbage BCD registers (e.g. year = 2085); all fields are now range-validated before the clock is trusted. NVS `last_unix_time` anchors are checked against both a lower bound (2023-11-14) and an upper bound (2040-01-01) to prevent a poisoned NVS value from propagating across reboots.
- **FT8 QSO override buttons.** During an active auto-QSO exchange (WAIT_RPT, WAIT_ROGER, WAIT_RR73), three buttons appear in the FT8 left pane: **Re-send** (amber — re-arms the current outgoing message immediately), **RR73** (blue — forces the RR73 message, skipping the report step), and **73** (green — fires the 73 sign-off and ends the QSO). Useful on a busy band where the auto-engine falls a slot behind or the state machine needs a manual nudge.
- **FT8 filter "Show only CQ callers".** New toggle in the CQ-run reply filter modal: when enabled, the decode list shows *only* rows where the station is calling CQ — useful when scanning for stations to work without exchange-traffic noise filling the list.
- **SWR auto-reset.** After each FT8 TX burst, if the post-burst `SW;` readback shows SWR > 4.0 (indicating the QMX SWR-protection latch tripped), the firmware automatically cycles `TX;` / 150 ms / `RX;` to clear the latch — so the radio is ready for the next TX slot without operator intervention. Requires QMX firmware 1.03.000+.

### Shipped in v0.15.18 — 2026-06-17 UTC

- **TX clash warning.** `ft8_tx_is_clashing()` scans the live heard-station table against the armed TX tone (±1 bin / ~50 Hz guard). When a collision is detected the ARMED/ACTIVE FT8 status label turns red-orange and shows "⚠ FREQ BUSY" instead of the normal amber — a visual heads-up before the burst fires so you can retune to a clear slot.
- **WiFi on/off toggle.** A "WiFi initiated" checkbox in the settings drawer WiFi section lets you disable WiFi entirely (NVS-persisted, default on). Useful for POTA/field sessions where WiFi is unavailable or unwanted — no WiFi startup, no SNTP, time comes from QMX or RTC only.
- **Deferred CAT mode write.** `cat_request_mode()` queues a mode change through the poll task via a `volatile` flag, the same pattern as the SSB bandwidth deferral — prevents a CDC pipe race when mode and frequency changes are triggered close together from the LVGL thread.
- **Show-password redesigned.** The WiFi modal's show/hide password control changes from an eye-icon button alongside the field to a "Show password" checkbox below it. The password textarea also widens to fill the full panel width.
- **Drawer checkbox styling.** The IQ balance, flat-spectrum, and diagnostic-log drawer controls are converted from LVGL switches to themed square checkboxes via a shared `make_drawer_checkbox()` helper — consistent visual language with the new WiFi toggle.
- **FT8 left-pane spacing.** Tighter padding (`pad_top(8)` instead of `pad_all(16)`) and upward nudges for the freq label and slot-countdown bar make better use of the narrow left pane.

### Shipped in v0.16.0 — 2026-06-18 UTC

- **ADIF QSO logging.** Every completed FT8 QSO is automatically written to an ADIF v3.1.4 file (`/spiffs/qso.adi`) on the Tab5's internal flash. The file includes CALL, FREQ (MHz, 3 d.p.), BAND, MODE, SUBMODE (FT8 — required by LoTW TQSL and eQSL for digital credit), RST_SENT, RST_RCVD, QSO_DATE, TIME_ON, MY_CALL, MY_GRIDSQUARE, and GRIDSQUARE. The total QSO count appears in the web UI bottom bar as a download link ("N QSOs ↓") that streams the file directly. A `/api/adif/clear` endpoint lets you wipe the log from the web UI. An in-memory worked-call cache (loaded from the file at boot) powers the "Exclude worked-before" filter toggle (already present in the filter modal since v0.15.15).
- **FT8 time sync fix — SNTP is now authoritative.** The previous sync priority treated every QMX `TM;` response as potentially GPS-disciplined, so a non-GPS QMX clock could override a fresh SNTP fix and corrupt FT8 slot timing. The new rule: SNTP always applies to the system clock; QMX time is only applied when SNTP has not synced within the last 10 minutes (e.g. field operation without WiFi). This means a WiFi-connected unit always uses internet time and the non-GPS QMX is only a fallback.
- **FT8 pounce TX frequency fix.** Tapping a CQ station to answer them previously used *their* TX tone as our TX tone — immediately flagged as "FREQ BUSY" (occupied by the station you just clicked). The panadapter now calls `ft8_find_clear_tone_hz()` at click time to pick a free slot, the same way CQ-run does.
- **FT8 CQ-run TX frequency fix.** When a station answered our CQ, the QSO engine overwrote our CQ tone with the caller's tone and sent subsequent messages (report, RR73) on their occupied frequency. Our CQ tone is now held fixed for the entire exchange; only the target callsign changes.
- **TX power reading corrected (×2 fix).** The `PC;` CAT response encodes power as `value = watts × 5` (not × 10 as originally assumed). The "Last TX" readout now shows the correct wattage.
- **Settings drawer font enlarged.** Section labels and control labels in the settings drawer use montserrat_28 (was montserrat_24) for easier reading at arm's length.

### Shipped in v0.16.1 — 2026-06-19 00:10 UTC

- **FT8 time calibration modal.** New `[HH]:[MM]:[SS]` panel accessible from the FT8 screen via **Filter → Sync Time** (`main/ui/ft8_time_modal.c`). The SS box auto-syncs from decoded FT8 signal timing (sub-second correction via `time_sync_apply_correction_ms()`); HH/MM are editable via numpad for manual override. A blue SS frame means live FT8 tracking — tap to lock. Apply uses `time_sync_set_manual()` when HH/MM are edited, `time_sync_apply_correction_ms()` for SS-only. The bottom bar shows "UTC(FT8)" after an FT8-derived correction, and `TIME_SOURCE_FT8` was added as a 5th time source.
- **WiFi crash fix on first credential save.** `ensure_sta_netif()` now defers the `WIFI_STA_DEF` guard to just before each `esp_wifi_start()` call. The old guard ran before the SDIO/C6 link was up, so on newer Tab5 units with newer C6 firmware a duplicate default-STA handler caused a `netif_add` assert the first time WiFi credentials were saved (Roy's case).
- **Context-aware Re-send button label.** The FT8 QSO Re-send button now shows what it will send — "Re-send / JO45", "Re-send / -07", or "Re-send / R-07" — depending on exchange state (`ft8_qso_get_cur_extra()` + `s_lbl_resend`).
- **FT8 row selection UX (POTA field report, Ken KF0AYY).** Hold threshold for row selection lowered 700 → 250 ms, an 80 ms dim preview highlight shows which row is targeted, and a 20 px jitter tolerance lets selection survive a shaky finger before the gate fires.

### Shipped in v0.16.2 — 2026-06-19 12:40 UTC

- **QRZ Logbook + eQSL ADIF upload from the web UI.** New "QRZ ↑" and "eQSL ↑" links in the web UI bottom bar upload logged QSOs directly. QRZ posts one record per request to `logbook.qrz.com/api` (API key prompted once, saved server-side); eQSL batches up to 20 records per request to `eqsl.cc` (username + password). Both track progress as a plain uploaded-count in NVS and stop on the first rejection rather than skipping past it. `/api/status` exposes `qrz_key_set` / `eqsl_creds_set`.
- **mbedtls PSRAM fix — outbound HTTPS unblocked.** Switching `CONFIG_MBEDTLS_MEM_ALLOC_MODE` to `MBEDTLS_EXTERNAL_MEM_ALLOC` moved the TLS handshake buffers (16 KB+) off the pressured internal DRAM into PSRAM. This was the firmware's first-ever outbound HTTPS connection (SNTP is UDP), so the path had never been exercised — without it the QRZ/eQSL uploads failed with `ESP_ERR_HTTP_CONNECT`.
- **FT8 sync precision fix.** The slot's sync offset is now a robust outlier-rejecting average across *all* decoded candidates in the slot, instead of a single-candidate value that could be a false sync hit (the "SS run-away" reports). Also fixed a sub-second rounding error in the time-sync modal's SS display and added a brief blue-border flash (`SS_FLASH_MS=30`) on every fresh measurement.
- **FT8 decode list readability (Ken KF0AYY).** Own-call rows now render inverted (red fill + white text) instead of red-on-black, which tested as more readable in the field.
- **QSO override buttons widened.** The Re-send / RR73 / 73 buttons now fill the full left-pane width (Re-send 20% wider than RR73/73, since it carries more text).
- **Freq keypad layout persists.** The 10-Key / Phone digit-layout choice now survives reboots (`freq_kp_calc` NVS key).
- **Web UI polish.** Bottom-bar IP address removed; action buttons reordered (ADIF / QRZ / eQSL / Diag / Tab5Shot) and restyled to match the top-bar pills' amber-hover look; new Tab5Shot screenshot link; S-meter scale labels enlarged and brightened; WiFi indicator swapped from emoji to SVG.

### Shipped in v0.17.0 — 2026-06-19 18:49 UTC

- **M5Stack Tab5 snap-on keyboard support (SKU A164).** New driver `main/keyboard/tab5_keyboard.c` — the keyboard is an STM32F030C8T6 I2C slave at 0x6D on its own bus (SDA=GPIO0, SCL=GPIO1, I2C port 1), driven in String mode so the MCU returns ready ASCII (no host keymap needed). 50 ms poll task; auto-detected at boot and silently disabled (with a bus scan logged) if absent. A C port of M5Stack's `M5Tab5-Keyboard-UserDemo` (reference + protocol notes in `docs/tab5-keyboard-ref/`). The earlier abandoned attempt failed because it assumed a TCA8418 at 0x34 on a bus the keyboard isn't on. UI bridge in `ui.c` (runs on the keyboard task under `display_lock()`): characters type into the focused textarea; Backspace/Del delete; arrow keys move the cursor; Tab cycles fields in the modal; Enter clicks the dialog's Save button; Esc clicks Cancel (registered per-modal via `ui_kbd_set_buttons()`, wired into all six modals; Enter/Esc work even with no field focused). The freq keypad (no textarea) routes digits/Enter/Esc straight into its buffer. Special keys arrive as spelled-out name tokens (`esc`/`tab`/`left`/.../`enter`) with inconsistent casing, matched case-insensitively.
- **WiFi SSID scan-and-pick.** A Scan button in the WiFi modal lists nearby APs (`wifi.c` async scan API: `panadapter_wifi_scan_start()` offloads radio bring-up + `esp_wifi_scan_start` to a task so the LVGL thread never blocks; `WIFI_EVENT_SCAN_DONE` handler dedupes + keeps strongest). Picking a network fills the SSID field with the exact-case beacon name, avoiding the case-sensitivity trap (a field report: a lowercase-typed SSID silently fails with reason=201 NO_AP_FOUND). The picker is a single bordered window — title + scrollable list + red Cancel — styled grey-on-dark to match the modal; the selected row turns blue with a check mark before closing.
- **Intermittent boot crash fixed (LVGL thread-safety).** `ui_init()` took the LVGL lock but released it after `ft8_screen_view_init()`, then kept creating widgets (top-bar hit-zones, edge gesture strips, signature, tooltip, pinch timer) **unlocked**, racing the `esp_lvgl_port` refresh timer (`lv_display_refr_timer` → `lv_obj_update_layout` → `get_prop_core`, NULL style deref). Latent on all units; hardware whose refresh timing hit the window crashed once or twice before booting (reported on newer ST7121 units, root-caused from a field serial log via addr2line). Fixed by holding the lock across the whole of `ui_init()`.
- **Password show/hide eye-icon button** restored (replacing the v0.15.18 checkbox), positioned under the Scan button; the password field was shortened to match the SSID field width.

### Shipped in v0.18.0 — 2026-06-21 UTC

- **Faster FT8 decode — replies land in time on busy bands.** The spectrogram is now built continuously *while* the slot is captured (instead of all at once after it ends), and decoding runs across both ESP32-P4 cores. The decode finishes early enough that a reply or report can go out on the *immediate* next slot rather than slipping a full 15 s cycle — the lag several operators reported on busy 20 m. The decoder still uses the same proven ft8_lib; this is about timing, not a different algorithm. A slightly lower candidate threshold also nets a few more weak-signal decodes, mainly on quiet bands.
- **dBm scale on the spectrum.** A labelled dB scale is back on the panadapter — absolute dBm in normal mode, dB-above-noise-floor in flat mode — and is now drawn on the browser spectrum too, which never had it.
- **Memory channels fixed.** Saving a channel could store a corrupted frequency (e.g. 14.020 MHz saved as 140 Hz) and refuse to recall; channels now store and recall the full frequency. *(Ian G4LXX)*
- **Tap-to-tune direction fixed.** Tapping the right of the panadapter to tune up could jump *down* in the far-right (aliased) quarter of the display; taps now always tune in the direction you tap. *(Ian G4LXX)*
- **Band switching fixed.** If you'd parked a band outside its legal allocation you couldn't switch back to it until a reboot; the band button now falls back to the band centre only when the remembered spot is out of band — otherwise it still returns you to where you were. *(Ian G4LXX)*
- **Web reconnect fixed.** The browser spectrum could get stuck on "reconnecting" after a reload or network blip while the rest of the page kept working; the WebSocket now hands the session to the newest connection, so it always reconnects.
- **WiFi reliability on new Tab5 units.** Hardened the C6/ESP-Hosted bring-up against a duplicate STA-start that could assert on some newer units. *(Roy)*
- **macOS flasher guidance.** Clearer help for the common Mac snags — `brew install esptool` (pip3 often fails on recent macOS), the Gatekeeper "unidentified developer" prompt, and running `bash flash.command` to avoid the chmod/permission hurdle. *(John K7JFW)*

### Shipped in v0.18.1 — 2026-06-22 UTC

- **Config backup / restore / edit (web UI).** New **Config ↓ / Config ↑** buttons in the browser bottom bar download and upload all settings *and* memory channels as one editable text file (`qmx-config.txt`, with `[settings]`/`[cq]`/`[ft8_filters]`/`[memories]` sections). Back it up before a clean flash and restore in seconds, edit everything in a text editor instead of on the touchscreen, or share just the `[memories]` section as a band plan with another operator. Import merges (only the keys present change). The file holds secrets (wifi_pass/qrz/eqsl) in clear text = full backup; strip those before sharing.
- **Clean / erase-all flash option.** The flasher now asks *normal or clean* just before writing. A clean flash wipes the whole chip first (`esptool write_flash -e`) — clearing a stuck stored state (e.g. WiFi that refuses to turn on). It erases **all** saved settings, so back up with Config ↓ first.
- **Memory channel recall fixed.** Recalling a channel could leave the Tab5 display frozen on the old frequency — and block band changes afterwards — while the QMX actually retuned. Recall now moves the display immediately and applies the saved mode reliably (through the CAT poll task, so it can't be dropped by the rate-limiter). *(Ian G4LXX)*
- **Panadapter ⇄ FT8 settings stick again — and FT8 is always DiGi.** Each mode reliably remembers its own frequency across switches, and entering FT8 now always forces the radio into DiGi instead of inheriting whatever mode (e.g. CW) the panadapter was on.
- **Reboot on fast mode-toggle fixed.** Quickly flipping Panadapter↔FT8 could spawn a second FT8 task that clobbered a shared decode queue and reset the unit; now guarded against a double-spawn. The CAT poll also rides out a transient USB hiccup instead of quietly stopping (which had frozen the on-screen frequency).

### Shipped in v0.18.2 — 2026-06-22 UTC

A stability patch — the headline fix is an idle reboot that hit anyone running with WiFi and the web UI open.

- **Idle reboot fixed (the big one).** Units left running with WiFi up and a browser connected to the web UI would reset after a few minutes of "idle" — caught on a serial capture as an internal-RAM exhaustion in the WiFi co-processor's SDIO receive path. The ESP-Hosted SDIO driver was running in *streaming* mode, which re-allocates a fresh internal DMA buffer for each larger burst; with the Tab5's tight internal RAM, sustained WiFi receive eventually couldn't get one and asserted. Switched the SDIO RX path to a recycled fixed-size buffer pool (`RX_NONE`), so after warm-up there are no runtime DMA allocations to fail. Soaked 13+ minutes with a browser connected vs. crashes at under 4½ minutes before. *(Caught via serial backtrace.)*
- **Web UI no longer freezes / needs manual reconnects.** Two coupled bugs: stale WebSocket sockets were abandoned without being closed, so a few freeze→reconnect cycles exhausted the LWIP socket table (`accept: ENFILE`) and the server stopped accepting connections; and a single transient send stall tore the whole session down. Now stale sockets are closed explicitly, transient stalls are ridden out instead of dropping you, TIME_WAIT is shortened so slots free quickly, the socket pool is larger, and the TCP window is bigger to smooth delivery. The waterfall/spectrum stream holds a steady 10 fps.
- **Bandwidth (BW) now changes from the web UI.** Picking a BW in the browser did nothing in CW mode — the web path sent a Kenwood `FW` filter command, which the QMX rejects (`?;`). It now sends the correct menu-manager command for CW (`MMCW|CW passband=`) and the three-write recipe for SSB, both routed through the CAT poll task (no command-race), and the BW value updates on both the Tab5 and the web pill.

### Shipped in v0.18.3 — 2026-06-22 UTC

Display ergonomics — waterfall tuning controls, an upside-down mounting flip, and a bigger Settings heading.

- **Waterfall display controls (new "Waterfall" drawer section).** Four live controls, all NVS-persisted, all visible immediately as new rows scroll in:
  - **Black level** (0–30 dB above each bin's noise floor that maps to black; default 9) — raise it to gate out near-noise haze and sharpen signal edges.
  - **Contrast** (10–80 dB span filling the colour ramp; default 45) — widen it so strong signals stop saturating into a fat blob and keep their shape.
  - **Adaptive floor** (0–100% blend between the per-bin adaptive floor and a single global floor; default 100) — dial back, or fully off, the per-bin tracker that can fatten signals.
  - **FFT window** (Blackman-Harris / Hann / Nuttall) — Hann gives the narrowest, sharpest signals; Blackman-Harris the cleanest skirts.
  The two mapping defaults moved from the old hardcoded +6 dB / 30 dB to +9 dB / 45 dB, which is already clearer on strong signals. This replaces the old compile-time-only flat-mode constants.
- **Flip display 180° (upside-down mounting).** A **Flip 180°** toggle at the very top of the settings drawer rotates the whole landscape view — for choosing which side the cables exit / aligning with the mount's edge features. Spectrum, waterfall, top bar and touch all follow automatically (pinch-zoom pan direction is corrected for the flipped case). Persists across reboots. The checkbox sits mid-row, not at the drawer edge, so it isn't toggled by accident when reaching for the drawer.
- **Larger "Settings" heading** for readability at arm's length.

*Also investigated but not shipped:* software I/Q image rejection (both a frequency-domain per-bin canceller and a manual by-eye null). Reverted — the ghost users were seeing is a **sample-rate alias** spaced exactly 48 kHz (the QMX's USB-audio rate) from the real signal, which is a QMX-side anti-aliasing characteristic and cannot be removed in the Tab5's DSP. True opposite-sideband I/Q images (within the window) remain handled by the existing adaptive I/Q balance.

### Shipped in v0.18.4 — 2026-06-23 UTC

Band-navigation upgrades, an FT8 decode fix, and a one-finger tuning gesture. (The auto-answer "robot" is built but **shelved** in this release — see the end.)

**FT8 decode**

- **Decoded tones are now recorded in real Hz.** Each decode's frequency was being stored as the decoder's internal coarse FFT-bin index (6.25 Hz per bin, measured relative to the start of the search window) rather than an actual audio frequency. Everything downstream treats that value as Hz — the reply tone the radio transmits on, the "find a clear frequency" CQ scan, and the busy-frequency clash warning — so all three were off by roughly 200 Hz plus a large scale error. Now converted to true audio Hz (using ft8_lib's own formula), so a station decoded at 1500 Hz is replied to at 1500 Hz. Verified on-air: 45 decodes across a busy 20 m, every one landing in the normal 200–2900 Hz FT8 passband, each station stable at the same frequency every cycle.
- **The station you're working decodes first.** While you're mid-exchange, the slot's candidate list is reordered so the partner's known tone is decoded before everyone else's. On a crowded band the decoder could otherwise spend the whole opening reply window working through unrelated signals, pushing your reply a full 15-second cycle late. This makes the existing reply-on-the-immediate-slot path fire on time when the band is full. (Pounce exchanges only.)
- **Band-aware "worked-before" filter.** The "Exclude worked-before" FT8 filter now keys off callsign **and band**, so a station you've worked on 20 m is still offered as new on 40 m.

**Band navigation & tuning**

- **Band-plan strip.** A thin colour strip below the frequency axis shows the CW / Digi / Phone segments of the current band with a marker tracking your VFO. A **Band-plan region** selector (Auto / Region 1 / 2 / 3) in the settings drawer shifts the segment boundaries to your IARU region.
- **One-finger pan ("stroll").** Drag the spectrum/waterfall horizontally with one finger to slide across the band; a live centre-frequency readout shows where you'll land and the radio retunes on release, clamped to the band edges. (Replaces the older two-finger drag; two fingers stays pinch-zoom.)
- **Snap-to-signal toggle.** A **Snap to signal** switch in the drawer (default on): tap near a signal and the VFO jumps to the strongest nearby peak; turn it off to tune exactly where you touched. Includes a fix so snapping works in **CW** — the search window now centres on the CW offset instead of the bare 12 kHz IF, where it previously missed the carrier (most visibly when zoomed in).

**Shelved / work-in-progress**

- **CW Audio** (demodulated CW to the Tab5 speaker) remains greyed out — it works but breaks up on the current USB-audio pipeline.
- **Auto-answer "robot"** (unattended CQ answering) is complete but **not yet on-air soaked**, and it keys the radio for real, so it ships **disabled**: the Filter-modal toggle is greyed and inert (tap → "Work in progress" toast) and the engine is hard-disabled in firmware, so it cannot transmit in this release.

### Shipped in v0.18.5 — 2026-06-25 UTC

**Band-aid fix for FT8 decode regression.** Root cause: e07f114 (CW audio shelved) introduced I2S/DMA contention and hot-path overhead that suppresses USB-audio pipeline throughput even when CW is disabled, degrading FT8 yield by 2–3× (avg 39→11 decodes/slot).

- **Regression root-caused via empirical bisect.** v0.18.0 sustained 39–45 decodes/slot; v0.18.1+ (which added e07f114 and d140485) collapsed to 11–15. Full revert of d140485 confirmed the decay was pre-existing (d140485 compounded it).
- **Two CW-audio hot-path calls disabled** (`cw_audio_preopen()` in main.c; `dsp_cw_forward()` in audio.c). Even when CW is off (default), these add I2S/DMA contention and per-sample-batch overhead on core 0, starving the concurrent UAC stream that FT8 decoding depends on.
- **Full d140485 commit reverted.** It introduced forced-mode changes on FT8 entry that, while helpful in isolation, couldn't overcome the underlying e07f114 pipeline bottleneck.
- **CW audio remains shelved** (greyed UI, no-op when disabled). Long-term fix requires full-rate UAC + async resampling or a dedicated core to avoid starving the audio consumer.

*(Diagnostic: late-session testing at fading-band time conflated band-conditions with regression, so the band-aid was tested on a quieter band; earlier same-day side-by-side comparison by the user proved the regression. The fix restores v0.18.0 decode yield on peak-band conditions.)*

### Shipped in v0.18.6 — 2026-06-26 00:24 UTC

**Correction to v0.18.5's claim above: it didn't restore v0.18.0 decode yield.** The night after v0.18.5 shipped, the user re-tested multiple releases back to back and found *no version after v0.18.0* sustained decode as well as v0.18.0 itself, even with the band-aid applied. Three more real regressions were found and fixed — but a same-night A/B afterward still showed a real, unresolved gap to v0.18.0.

- **`cw_audio_init()` was never disabled alongside `cw_audio_preopen()`.** The v0.18.5 band-aid disabled the two things CW audio actually *does*, but missed the task spawn itself: `cw_audio_init()` (`main.c`) unconditionally creates `cw_audio_task` at **priority 6 on core 1** — above `fft_task` (4, the audio ring's sole consumer for both the panadapter spectrum and FT8 capture) and both FT8 tasks (1) — looping forever on a 120 ms delay. Since the codec can never open with preopen disabled, the task does nothing useful, but it's still ~125 preemptions of `fft_task` per 15 s slot, all session, on every release since v0.18.1. Now also disabled.
- **3/4 of a separately-validated fix (commit `d140485`) was missing.** The v0.18.1 emergency revert threw it out entirely along with the actual e07f114 CW-audio regression it happened to be caught up with; only the FT8 double-spawn guard was ever cherry-picked back. Restored: the CAT poll task now tolerates ~20 consecutive transient CDC failures before giving up instead of dying permanently on the first one (was silently freezing the displayed frequency/mode for the rest of the session); FT8-entry "always DiGi" forcing and the Panadapter↔FT8 mode-restore step go through the reliable poll-task-routed path instead of a rate-limit-droppable direct write; the sticky-mode snapshot captures the freshest UI-commanded frequency instead of the lagging poll value; memory-channel recall uses an optimistic display update instead of a stale timer-based direct mode write.
- **`ui_push_spectrum()` was doing redundant LVGL work every tick.** This function runs at 10 Hz forever, on core 0, at the same priority as the USB audio producer — regardless of FT8/Panadapter mode, since the spectrum canvas is just hidden, not stopped. It was setting a label's opacity unconditionally every tick (LVGL can invalidate/redraw on a style-set even when the value is unchanged), a continuous cost competing with USB audio drainage. Now skips the call unless the opacity actually changed.

**Measured same-night, same-band, A/B testing (fading-band conditions, so the absolute numbers are conservative on all sides):** v0.18.0 averaged ~23 decodes/slot (5-slot sample); HEAD with only the `cw_audio_init()` fix averaged ~12/slot (8-slot sample); HEAD with all three fixes averaged ~15.2/slot (31-slot sample) — the third fix alone bought a real, statistically-meaningful ~25% improvement. **The gap to v0.18.0 is not fully closed.** Whether the remainder is a further residual regression or simply the band continuing to fade through the night (each test ran in a different few-minute window) is unresolved — next investigation should run a same-time-of-day comparison against v0.18.0 to settle it cleanly before chasing more code.

Also shipped this session:
- **FT8 CQ-run RST_SENT bug fix** — when a CQ-run responder sends RR73/73 immediately (skipping the normal signal-report exchange), `s_rst_sent` was never set, so the ADIF log recorded "599" instead of the responder's actual measured SNR. Fixed in `ft8_qso.c`'s `cqrun_answer()`.
- **FT8 distance-in-miles display option** — a "Distance in miles" checkbox in the settings drawer toggles the FT8 decode list's distance column between km and miles (reuses the existing great-circle distance calculation, just converts the displayed unit).
- **Bottom-bar diagnostic-log indicator** — a small red dot, anchored to the right edge of the battery-voltage text (tracks its actual rendered width via `lv_obj_align_to`, not a fixed offset), breathes (fades in/out) for as long as diagnostic logging is enabled — a glanceable reminder without opening the settings drawer. The firmware-version label (hidden in an earlier release to avoid overlapping the clock) is restored alongside it.

---

### Shipped in v0.18.7 — 2026-06-26 UTC

**FT8 decode-yield gap — CLOSED.** v0.18.6 left a real, unresolved gap to v0.18.0's decode yield after three regression fixes. Ran a controlled same-time-of-day A/B (midday, stable high-pressure conditions, 20 m) instead of another same-night test: built v0.18.0 in a separate worktree, full chip erase before each flash to eliminate any NVS/state carryover, two back-to-back 15-minute (60-slot) captures. Result: v0.18.0 and HEAD produced an *identical* 15.38 decodes/slot mean, with HEAD's distribution if anything slightly tighter (std dev 5.70 vs 6.65). The earlier "gap" was a band-fading confound — the prior test's two runs happened in different few-minute windows as the band faded through the evening — not a code regression. The v0.18.6 fix set (disabling `cw_audio_init()`'s ghost task, restoring `d140485`, skipping the redundant `ui_push_spectrum()` opacity set) is confirmed sufficient.

**FT8 auto-answer robot — un-shelved (live TX).** The robot (`main/ft8_robot.c`) was feature-complete since v0.18.4 but held back pending an on-air soak test that kept getting deferred. Decision made to ship it rather than wait indefinitely — the operator remains responsible for their own station, same as any other unattended digital-mode software. The "Auto-answer CQ with priority:" row in the FT8 Filter modal is un-greyed, `robot_en`/priority now actually persist, and a permanent (not one-time) "⚠ Transmits unattended — never leave running unsupervised" warning shows whenever the checkbox is checked.

**CQ tone auto-relocation.** Previously, `ft8_tx_is_clashing()` only showed a "⚠ FREQ BUSY" warning when another station drifted onto your CQ tone — the CQ kept transmitting on the now-occupied tone indefinitely, stepping on whoever was legitimately there, since clear-tone selection only ever happened once, at the moment Call CQ was pressed. `ft8_qso.c`'s new `relocate_cq_tone_if_clashing()`, checked on every CQ no-answer cycle, now re-scans and hops to the nearest still-clear slot when a clash is detected. An active exchange's tone still stays locked to the partner for the whole QSO, same as before — only idle CQ-between-cycles self-heals.

**Time sync: real priority bug fixed + new continuous FT8 auto-sync.** `time_sync_notify_qmx()` gated the QMX RTC fallback on "SNTP synced within the last 10 minutes" — but ESP-IDF's SNTP client only re-fires its sync callback roughly once an hour once synced, so that check looked "stale" for most of every hour even with WiFi healthy throughout, letting the QMX's free-running non-GPS RTC silently overwrite the system clock every 5-minute poll. Caught live, mid-QSO, as the FT8 slot clock jumping ~2 s off. Now gated on `wifi_is_connected() && wifi_time_is_valid()` instead, matching the documented "SNTP always wins when WiFi is up" priority.

Also new: the per-slot robust FT8 timing average (previously only applied via a manual Sync Time modal tap) is now **auto-applied to the system clock every slot** while FT8 is decoding — this tracks the actual on-air population's timing, which matters more for working people than absolute GPS/NTP truth if the two ever diverge. A damping gain (apply only ~30% of each slot's raw measurement) keeps it from chasing measurement noise — field data showed the undamped version oscillating ±200–300 ms slot to slot. The auto-sync path skips the QMX CAT push (a blocking, non-poll-task-routed CDC write) that the manual modal path still does, since that's unsafe to call from the decode hot path.

**FT8 own-call highlight fix.** The red own-call row highlight's callsign cache was only refreshed in `ft8_screen_view_show()` (i.e. on switching *into* FT8 mode) — setting your callsign via the CQ modal while already on the FT8 screen never re-triggered that, so the highlight stayed dead until a mode bounce. Now refreshed every cycle inside `rebuild_list()`, which already reloads settings every ~1 s.

**Filter modal layout fixes.** All eight checkboxes in the FT8 Filter modal now render at a consistent size — pixel-measured on real hardware that giving a checkbox actual label text made LVGL size its indicator ~30% bigger (41×41 vs 31×32) than a textless checkbox, and a style override on the indicator part had no effect. Fixed by making every checkbox textless with a separate label object placed beside it (the same construction the rows next to the textareas already used correctly), fixing an ordering bug along the way (label was aligning to the checkbox's pre-positioned default, not its final position). The four filter checkboxes are now stacked in one left-aligned column. Priority dropdown restyled to match the window's contrast (darker background, matching text colour on both the closed box and the opened list) and resized so "Most distant" isn't clipped at the bottom of the screen.

**FT8 distance-in-miles fixes.** The checkbox was in the panadapter-only "Snap to signal" drawer section, so it was invisible while in FT8 mode (the FT8 drawer hides non-FT8 sections) — and even when accessible, the decode-list column header was hardcoded to "KM" and never updated to "MI". Now in its own drawer section shown only in the FT8 drawer, with the header updating live with the setting.

**Recovery flasher port auto-detection.** `flash-recovery.bat`/`flash-recovery.command` (used after the v0.18.5-hotfix bootloader-corruption incident) hardcoded `COM3` / `/dev/cu.usbserial-*` respectively — a field report (Samuel W7STF) hit exactly this on a machine where the Tab5 enumerated as COM12. Both scripts now auto-detect the port the same way the main flashers do (low-number-first retry on Windows, broader device glob on Mac), and both also picked up the esptool v5+ `erase-flash`/`write-flash` hyphenated-subcommand fix the main flashers already had. The Mac script also had a stray `set -e` that would have aborted the whole retry loop on the first wrong-port attempt — removed.

---

### Shipped in v0.18.8 — 2026-06-27 UTC

**ARRL Field Day FT8 exchange mode.** Built and verified the same weekend as Field Day 2026 itself. FT8's CQ/QSO message format has a dedicated type for this (`WA9XYZ KA1ABC R 16A EMA` — the same one WSJT-X uses), but `ft8_lib` only had the message type *enumerated*, never implemented (confirmed also missing upstream in `kgoba/ft8_lib`). Implemented `ftx_message_encode_arrl_fd`/`decode_arrl_fd` in `components/ft8_lib/ft8/message.c` — the bit layout (`call1(28) call2(28) ir(1) class-number(4) class-letter(3) section(7)` + the standard `n3`/`i3` type bits) and the 86-entry ARRL/RAC section table were verified **byte-for-byte** against WSJT-X's own `packjt77.f90` source, not guessed at.

- **Settings:** `field_day_en` + `fd_class`/`fd_section` (e.g. `16A`/`EMA`), NVS-persisted. UI lives in the existing FT8 Filter modal: a checkbox plus Class/Section text fields.
- **QSO machine integration** (`ft8_qso.c`): the initial grid-exchange message is unchanged; the report-equivalent step carries class+section instead (no `R` the first time, `R`-prefixed when echoing back). Required generalizing the message-token parser (`split_msg3`) since the exchange field can now contain embedded spaces, which the old fixed 3-token `sscanf` silently truncated.
- **Call CQ auto-tags `CQ FD <call> <grid>`** while the mode is on, using FT8's existing "CQ modifier" mechanism (same as `CQ POTA`/`CQ DX`) — and **replaces** any other modifier the active preset carries, since the wire format only has room for one and FD signalling should win for as long as the mode is enabled. The long-press CQ preset editor reflects this: while Field Day mode is on, all three presets are dimmed and disabled (editing them is moot — the live behavior is forced) and a **live preview line**, computed via the exact same function the real TX path uses (never a second hand-maintained string), shows precisely what will be transmitted. Cancel is the only button left active.
- **ADIF logging:** `CONTEST_ID=ARRL-FD`, `STX_STRING`/`SRX_STRING` (literal `<class> <section>` text), `ARRL_SECT`/`MY_ARRL_SECT`.
- **Verification, given this is live-TX bit-packing code:** an independent Python re-implementation of the field math (10 round-trip cases); a boot-time on-device self-test (`ft8_arrl_fd_selftest()`) that encode/decodes 7 cases including the literal WSJT-X example messages and the `n3=3`/`n3=4` range-split boundary (`ntx`=1/16/17/32); and — the strongest available proof short of a real second station — an **end-to-end self-test** (`ft8_arrl_fd_e2e_selftest()`) that encodes a message, synthesizes its actual GFSK audio waveform (a heap-safe port of `ft8_lib`'s own `gen_ft8.c` demo synthesizer — the original uses ~620 KB of stack-allocated VLAs, fine for a PC demo but an instant stack-overflow panic on an ESP32 task), and feeds it through the **real** on-device `monitor_process`/`ftx_find_candidates`/`ftx_decode_candidate` pipeline — the literal code path live RF goes through. All confirmed PASS on actual hardware. (One real bug caught and fixed in the process: the e2e test crashed with a stack-protection fault when first run inline in `app_main` — the FFT/monitor machinery needs the same ~64 KB stack `ft8_task` gets, far more than the "main" task's 8 KB; moved to its own task.)
- A small fixed-keyboard-position UX bug was fixed along the way: the FT8 Filter modal's on-screen keyboard popped up at the bottom of the screen, covering the new Class/Section fields (which sit near the bottom of that modal) while typing — those two fields now pop the keyboard at the **top** instead; every other field in that modal is unaffected.

**FT8 simulation mode.** A `"FT8 Simulation Mode"` checkbox in the FT8 settings drawer (FT8 screen only, per request) lets you practice a full QSO — pounce, CQ-run, and Field Day exchanges — with zero real stations and, critically, **without ever keying a real, possibly-connected QMX**.

- **Phantom stations** (`ft8_sim.c`, new module): two fixed identities (`W1AW`/FN31, `K9ZZ`/EN52/class `5B`/`WCF`) periodically "call CQ" by running a real message through the exact same encode→GFSK-synthesis→decode pipeline the Field Day e2e self-test validated (`ft8_synth_and_decode()`, exported from `ft8_test.c` for this purpose) and injecting the result into the normal decode list via `ft8_screen_record_decode()` — so what shows up is something that genuinely round-tripped the real receive pipeline, not hand-built text.
- **Reply scheduling:** the module polls `ft8_tx_get_status()` for the rising edge to ACTIVE and reads `ft8_qso_get_state()` immediately after — which already reflects what `ft8_qso.c` just armed *this* TX to wait for — to decide the phantom's reply content (grid/report, RR73, or Field Day class+section) and fires it on the correct next opposite-parity slot. This module never reaches into `ft8_qso.c`'s internals; it only ever feeds the same decode-list input a real signal would, so the QSO state machine can't tell the difference — confirmed live: a full simulated Field Day QSO with K9ZZ logged to ADIF with `CONTEST_ID`/`STX_STRING`/`SRX_STRING`/`ARRL_SECT`/`MY_ARRL_SECT` all populated correctly.
- **Hard TX interlock** lives in `ft8_tx.c`, not in the simulator: `ft8_tx_run()` and `ft8_tx_arm()` both check `sim_mode_en` directly and skip every `cat_*` call (the `TX;`/`TA<freq>;`/`RX;`/`PC;`/`SW;` sequence, the Digi-mode pre-flight's `cat_set_mode()`, the poll-pause) — logged instead. The interlock is unconditional regardless of target callsign, so a real QMX connected during a simulated session never receives a byte.
- **Breathing red bezel:** a 10 px red border around the entire screen, pulsing continuously, shown the instant the checkbox is checked (any screen/modal) — added after the first version shipped with zero visual feedback, which looked like "nothing happens" when toggled. Re-foregrounds itself every second so a later-opened modal (also a child of the same LVGL screen) can't end up drawn on top of it.
- Simulated QSOs log to the same ADIF file as real ones (no special-casing — verified live), which is useful for testing the logging/upload path but means clearing the log afterward if you don't want practice contacts mixed with real ones.

**Flasher safety re-verified, not re-touched.** Given this session's Field Day urgency involved a lot of rapid iterate-build-flash-test cycles, explicitly re-checked `flash.bat`/`flash.command` against the v0.18.7 fix (write the full-chip `merge_bin` image at `0x0`, not `0x10000` — see [[project_merged_bin_offset_bug]]): both scripts are unchanged and still correct, with the explanatory comment intact. No flasher changes shipped this release; the merged binary/flasher zip for this version were deliberately **not** built or published as part of this wrap-up — held until manual on-device flash verification, per the operator's explicit request given the flasher's prior bricking history.

### Shipped in v0.19.0 — 2026-06-28 UTC

**FT4 TX: safety gate lifted.** FT4 RX was fully implemented and tested since v0.18.x (decoding at 0-3 stations per slot, 140-candidate pool, sub-millisecond latency on mode switch via buffer clear). TX was gated behind an unverified CAT cadence concern (48 ms per symbol vs FT8's 160 ms). Three consecutive FT4 CQ bursts fired on real QMX hardware with all ~105 TA commands sent cleanly at 48 ms intervals (~5 s on-air each), zero dropped commands, zero timeouts. Power/SWR readings normal (5.8W @ 1.28, 5.7W @ 1.28, 0W @ 1.00 — power varies within a burst). Safety gate removed from `ft8_tx.c` (`ft8_tx_arm()` and `ft8_tx_run()`); log message updated to reflect FT4 is now live. FT4 now operates identically to FT8 at the app level — only protocol-aware timing differs (7.5 s slots, 6.25 Hz tone spacing, 105 symbols @ 48 ms each).

**Buffer clear on mode/band switches.** When switching between FT8 and FT4 modes, or tuning to a different band within the same mode, the decode list now flushes stale decode entries. Prevents working old signals from a previous band/protocol context. New `ft8_screen_clear()` function (mutex-protected), called from `apply_freq_preset()` on mode switch and from `ui_update_frequency()` on band change (tracked via `s_last_band_idx`). Tested on hardware: builds clean, mode/band switches flush the list cleanly.

### Shipped in v0.19.1 — 2026-06-28 UTC

**New project homepage: [tab5.lav.dk](https://tab5.lav.dk).** There is now a dedicated website for the QMX Panadapter. It carries the full user guide, a quick-start, the hardware and troubleshooting reference, and a releases page — all as ordinary web pages you can read in a browser. If you'd rather not navigate a code-hosting site, this is the friendlier way in: open [tab5.lav.dk](https://tab5.lav.dk), read the guide, and follow the links to the download you need. GitHub remains the home of the source code and the actual release files (firmware and the one-click flasher); the website simply presents the same documentation in a more approachable form and points you to those downloads. Nothing about how you install or update the firmware changes — the site is purely a more comfortable front door.

**WiFi/upload robustness under full load.** Uploading a logbook (QRZ or eQSL) from the web UI while the panadapter was actively receiving FT8 could previously reboot the device or drop its WiFi. Two independent causes were found and fixed:

- **Reboot under load.** The WiFi stack's internal transmit buffers were drawn from a small pool of fast on-chip memory that the audio, FFT and display also depend on. Under a busy moment that pool could run dry and the device would reset. The fix moves the WiFi transmit buffers and the 64 KB audio capture ring into the large external PSRAM, leaving the on-chip memory free for the real-time signal path. Verified with 2.6 hours of continuous FT8 + web use, no resets.
- **Upload stalling.** Even without a reset, the secure (HTTPS) connection to QRZ/eQSL could time out while FT8 decoding kept the processor busy. During an upload or a log/diagnostic download the panadapter now briefly steps the FFT/FT8 work aside so the transfer can complete, then resumes automatically. In practice one FT8 cycle is skipped during the transfer and recovers on its own. This is a deliberate, light-touch trade so that routine file handling works without having to stop anything by hand.

Also adds a small always-on memory monitor to the diagnostic log for future field troubleshooting. No user-facing UI changes; settings, memories and logs are all preserved across the update.

### Shipped in v0.19.2 — 2026-06-29 UTC

**USB reconnect fix: QMX power-cycle/reconnect no longer breaks audio+CAT.** Root cause: once WiFi connects, internal SRAM fragments down to a ~31 KB largest free block; USB endpoint allocation for UAC (audio) and CDC-ACM (CAT) needs a contiguous DMA-capable internal block, so it could fail on a QMX reconnect or power-cycle that happened after WiFi was already up. First-boot connections always worked (heap still unfragmented at that point), which is why this symptom only showed up after a reconnect. Fixed by enabling `CONFIG_USB_HOST_DWC_DMA_CAP_MEMORY_IN_PSRAM=y` — the ESP32-P4's USB DMA engine can address PSRAM directly, so USB transfer buffers now go there instead of competing for scarce internal RAM.

**microSD auto-archive.** When a FAT/exFAT microSD card is inserted, the diagnostic log, ADIF log, and a config export are now automatically mirrored to `/sdcard/qmx-panadapter/` in the background — no setup needed beyond having a card in. A red "SD" dot breathes in the bottom bar while a card is mounted. Card presence is detected by probing (the Tab5's SD slot has no card-detect line), so insertion/removal is picked up within a few seconds either way. (An on-demand "save screenshot to SD card" button was prototyped alongside this but removed before release — it reproducibly knocked WiFi offline by colliding with the WiFi co-processor link on a shared SD/WiFi hardware bus. The existing web-based screenshot is unaffected and unchanged.)

**Diagnostic log now always-on and persists across power loss.** Previously the diagnostic log was an opt-in switch and lived only in RAM (lost on power-off). It's now captured automatically from boot, and a rolling copy is also saved to internal flash, so a log from a field session is still available after a battery pull or power cycle — downloadable from the web UI ("Diag(saved) ↓") even with no SD card inserted. With a card inserted, the full session log is also mirrored to the SD card.

**Smaller heap fixes.** Two unrelated memory-pressure fixes bundled in alongside the above: the SD card's sector-size setting was corrected for real-world cards (was causing mount failures on some cards), and LVGL's internal memory pool was moved from a fixed 256 KB block of scarce internal RAM into the much larger external PSRAM, freeing that RAM up for the rest of the system.

**Crash fix: QMX disconnect/power-cycle could reboot the Tab5.** Found from a field serial capture (Dirk DK7CVD) reproducing a crash specifically after using the QMX's SWR Tune submenu, then power-cycling. Root cause was a race between two of our own background tasks: when the QMX drops off USB, the link task's cleanup closed the USB CDC handle while the poll task could still be mid-retry on that same handle (the v0.18.6 "tolerate 20 consecutive transient failures" tolerance widened this window enough to hit it in practice). The two collided inside the USB host driver and the resulting error was fatal. The link task now waits (bounded, a few seconds) for the poll task to actually exit before closing the handle.

**QMX IQ mode: now verified, not assumed.** The panadapter has always sent `Q9 1;` on connect to put the QMX into I/Q output mode, but only checked that the USB write itself succeeded - never that the radio actually accepted it. Added a readback (`Q9;`) right after, logged as confirmed-on or a clear warning with the raw response. This surfaced a real case: on the QMX `1_04` beta firmware, a user's radio showed IQ mode still disabled in its own System Config menu despite the write reporting success. **The `1_04` beta firmware is not yet verified with the panadapter at all** - CAT command behavior may differ from `1_03_002`/`1_04_002`'s tested baseline (e.g. `MD8;` is repurposed as a Tune-mode indicator on `1_04` and isn't currently recognized, just shown as an unlabeled mode). If you're on `1_04`, watch for this IQ-mode warning in the diagnostic log; staying on `1_03_002` remains the known-good combination for now.

**FT8 continuation messages no longer resend on every single exchange step.** A real QSO log showed every reply (report, RR73, 73) being transmitted twice. Root cause: the capture+decode pipeline for one slot (~15.1s capture + ~1.5s LDPC decode) takes slightly longer than the 15s slot itself, so decoding the partner's reply would routinely finish just *after* we'd already re-armed and re-fired the previous message for the next slot - guaranteed, not occasional, since most of a busy band's ~140 sync candidates are false positives that always burn the full LDPC iteration budget before failing (the decoder's only early-exit is on success). `FT8_LDPC_MAX_ITERS` lowered 30 → 15, cutting decode time roughly 25-30% on busy slots in on-air testing (~1.5s → ~1.0-1.3s). This reduces how often a continuation message needs a redundant resend; it does not fully eliminate it, since the capture window alone already runs slightly longer than the 15s slot before decode even starts - closing that the rest of the way would mean trimming the capture margin itself, which is deliberately conservative to avoid reopening the v0.15.1 clock-drift bug. Soak-tested live: QSOs complete correctly either way, this only affects how many cycles each step takes.

### Shipped in v0.19.3 — 2026-06-30 UTC

**FT4 clock-sync timing was silently wrong, now fixed.** The per-candidate timing-offset calculation (`decode_candidate_range()` in `ft8_test.c`) hardcoded FT8's block geometry (1920/960 samples) regardless of which protocol actually decoded — FT4 uses 576/288, so the computed offset was off by roughly 3.3× whenever it ran against an FT4 decode. A prior release had noticed the auto-sync *consumer* of this value would be unsafe for FT4 and gated its application off, but left the underlying calculation itself wrong, so the manual "Set and Sync the Clock" modal was still silently computing garbage offsets if ever used while in FT4 mode. Fixed at the source by reading the correct per-protocol fields already available on the decode candidate, and the FT8-only auto-sync gate was removed now that the math is right for both protocols. Three small UI follow-ups landed the same day once this was confirmed fixed: the bottom-bar clock now correctly shows `UTC(FT4)` instead of always `UTC(FT8)` while in FT4 mode; the Filter modal's "Sync Time" button (previously hidden in FT4, since it would have produced garbage corrections) is back; and the time-sync modal's hint text/flash label/log line say "FT4" when appropriate instead of always "FT8". Verified on hardware.

**Frequency-entry popup now remembers where you put it.** Requested by Samuel W7STF (groups.io #172940). Drag the popup by its "Enter freq" title label — the only non-button area — to reposition it anywhere on screen; the position is remembered across reboots and used the next time you open it, instead of always re-centering. Shared by both the top-bar keypad and the Memory-channel picker, since both use the same popup.

**Memory channel grid: drag-to-move, mode colours, and input validation.** Long-pressing a memory channel and dragging it onto an empty slot now moves that channel's saved frequency/mode there, snapping into place on release — previously the only way to do this was edit each slot by hand. Tapping an already-empty slot now opens the editor directly. Entering a frequency outside the legal band edges is now rejected immediately, before the editor even opens, instead of silently accepting it. Mode is shown before frequency on each button (was the other way round), and CW/DiGi/USB/LSB each now get a distinct, consistent colour shared between the memory grid and the frequency keypad's mode selector — USB was previously too close in shade to CW and easy to misread at a glance.

**Frequency keypad can now be resized, and a few rough edges removed.** Pinch or swipe up/down on the keypad to toggle between the normal and a smaller layout; your choice is remembered across reboots. The faint background dimming behind any popup (keypad, memory picker, and others) was lightened from ~70% to ~40% opacity so the spectrum and waterfall stay visible underneath instead of being mostly blacked out. Tapping outside the keypad no longer silently cancels what you were entering — Cancel or Enter are now the only way to close it.

**Band-plan strip improvements.** The coloured band-plan strip below the frequency axis now tracks your actual zoom and pan live (it used to show a fixed view regardless of zoom level), shows your current filter passband at band scale alongside the existing CW/Digi/Phone colour zones, and can be dragged directly to retune — tap to jump straight to a frequency, or drag to scrub with a live frequency readout before releasing. A couple of touch-handling bugs that let the band-plan strip and the spectrum underneath both respond to the same touch (causing odd double-actions) were also fixed.

**ADIF log viewer rebuilt as a proper aligned table.** The on-device QSO log viewer previously padded text with spaces to fake column alignment, which never actually lined up in a proportional font. It's now genuinely column-based, with each row's fields independently width-aligned. Also added: a sticky header row that stays pinned while you scroll, a Country column (looked up from the callsign), a Mode column (so FT8 and FT4 QSOs are distinguishable in the list, which they weren't before), the Report column split into separate Sent/Rcvd values, even-numbered rows lightly shaded for easier scanning on a long log, and a wider panel so nothing wraps awkwardly.

**FT8/FT4 transmit confirmation dialog improvements.** Reported by Dirk DK7CVD (groups.io item #17): added up/down nudge buttons to the TX confirm dialog so you can move to the row above or below without redoing the hold-and-drag selection gesture from scratch, plus a small colour legend clarifying what the green "Transmit" and blue "Auto Pounce" buttons each do. Selecting a decode-list row by a quick, deliberate tap now also works directly — previously a tap always required an arbitrary hold first before anything happened, which looked broken. The confirm dialog's countdown timer and title also now correctly account for FT4's different (7.5-second) slot timing instead of always assuming FT8's 15-second slots.

**FT4 decode quality fix.** A decoder iteration-count reduction intended specifically for FT8 (to reduce a known message-resend issue — see the v0.18.x notes above) had been unintentionally applied to FT4 decoding as well, since the two protocols share the same decode function. This noticeably hurt FT4 decode performance. FT4 now uses its own, separate iteration budget, restored to its original value — FT8 is unaffected.

**QRZ/eQSL upload reliability, round two.** The WiFi-stability fix for logbook uploads shipped in v0.19.1 turned out to be incomplete — a field report (with a live serial capture) showed WiFi could still die during an upload if a microSD card was inserted, because the v0.19.2 SD auto-archive feature didn't yet know to stay out of the way during an upload the way other subsystems already did. Fixed by having the upload process also briefly pause the SD archive task for its duration, plus a short staggered resume afterward (releasing all three paused subsystems at the exact same instant was itself creating a worse traffic spike than normal operation). Also fixed: the upload result popup always read "undefined QSOs uploaded" regardless of what actually happened, due to a mismatch between how the upload now reports progress and how the popup read it; and a duplicate internal field on every logged QSO that could cause QRZ to permanently reject all *future* uploads once one bad record was hit — both fixed, with older log entries automatically repaired in place so nobody needs to do anything.

**Web UI freeze duration capped.** A stale, half-dead browser connection to the live web view could previously leave it looking frozen for up to ~30 seconds before recovering, far longer than intended. Now capped at 5 seconds regardless of how slowly the underlying connection fails.

**Documentation:** the microSD Auto-Archive feature (shipped in v0.19.2) is now actually documented in the User Guide — the write-up was drafted at the time but never made it into that release.

**QMX IQ-mode handshake now retries, and tells you if it ever fails.** v0.19.2 added a readback check after the `Q9 1;` IQ-mode-enable write (see above) but only logged a warning on failure and moved on — the session then ran with IQ mode silently off for its entire duration. A field report (Dirk DK7CVD, groups.io #172933) traced a confusing, hard-to-reproduce symptom straight back to this: the panadapter signal would appear shifted, could be tuned across the *entire* 48 kHz window using the QMX's own VFO knob, and audio was only present once retuned back into range — only fixed by power-cycling the QMX. This is exactly what happens without IQ mode: the radio streams plain (non-IQ) audio instead of a centred baseband. It was initially misdiagnosed as a possible spectrum/waterfall rendering desync before Dirk's SD-persisted diagnostic log (a feature shipped in v0.19.2) showed the real cause: `QMX IQ mode NOT confirmed (raw='(no response)')`.

Fixed two ways:
- The `Q9 1;`/`Q9;` handshake now retries up to 4 times (300 ms apart) before giving up, instead of trying once. Verified live on the dev bench the same evening — the very first attempt reproduced Dirk's exact `(no response)` failure, and the second attempt confirmed IQ mode ON, both within under a second of each other.
- If all 4 attempts still fail (rare, but possible), a persistent red banner now appears across the top of the screen telling you immediately, with the suggested fix — instead of a log line nobody is watching live.

**Tab5 crash investigation opened, not yet resolved.** While investigating the above, Dirk's diagnostic log also showed 4 unrelated `panic/exception` resets in a single session — a real firmware crash, not a power-button reset. The diagnostic log can't capture the actual fault (panics bypass the logging hook entirely, by design — see CLAUDE.md's diagnostic-logging notes), so root-causing this needs a continuous serial capture (`tools/capture_serial_log.ps1`) from the field next time it happens. Tracked as TODO item #27b; no fix shipped this release pending that data.

### Shipped in v0.19.4 — 2026-07-03 UTC

This release is almost entirely about making **FT4 actually usable**. FT4 shipped in v0.19.0, but in practice it decoded poorly, kept resetting itself, and couldn't reliably complete a QSO. Four separate faults were stacked on top of each other — each one hiding the next — and all four are now fixed. On the bench, FT4 went from "no answers, lots of signal, confusing display" to completing and logging a real QSO.

**FT4 decode reliability — the big one.** The FT8/FT4 engine uses two capture buffers so it can decode one time-slot while receiving the next. On this hardware the internal memory is very tight, and one of those two buffers ended up with its FFT workspace in slow memory instead of fast memory — so *every other slot* ran its analysis about 10× too slowly and decoded nothing. FT8's longer 15-second slots mostly hid it; FT4's tight 7.5-second slots did not. Both buffers now share a single FFT workspace pinned to fast memory, which also frees up scarce internal memory as a bonus. Result: steady decoding on every slot instead of every other one.

**"FT8 stuck — resetting audio" no longer fires during normal operation.** A safety watchdog meant to recover a genuinely wedged receiver was mis-triggering on any quiet moment — including the middle of a QSO — and its recovery action wipes the decode list and briefly resets the receiver, which is exactly what was causing the "screen goes almost empty and slowly fills back in" you may have seen, and what was timing out otherwise-good contacts. It's now much harder to trigger and never fires while you're transmitting or mid-QSO.

**Slot clock no longer jumps around in FT4.** The Tab5 gently nudges its clock toward the collective timing of the stations on air (so you stay in sync with the people you're actually working). That nudge had no upper limit per slot, and FT4's noisier measurements were yanking the clock by up to ~¼ second every slot — enough to make the on-screen slot countdown visibly jump. The per-slot adjustment is now capped, so a genuine drift is still tracked smoothly but no single noisy reading can shift the clock visibly.

**FT4 EVEN/ODD indicator now correct.** The slot countdown and the EVEN/ODD markers were computed on FT8's 15-second grid even in FT4, so they flipped only every *other* FT4 slot (showing E E O O instead of E O E O) and disagreed with when the radio actually transmitted. All the slot-parity indicators now use the active mode's real slot length.

**QMX IQ-mode confirmation hardened again.** Following up the v0.19.3 handshake-retry fix, the IQ-mode readback could be fooled by the QMX's own command echo arriving at the wrong moment and report "confirmed" when IQ mode was actually still off (which streams non-IQ audio → 140 candidates, 0 decodes). The readback now waits for that echo to clear before checking, so the confirmation is trustworthy.

**Frequency keypad is now see-through.** The on-screen frequency entry pad (opened from the top bar) is now translucent, so the live panadapter stays visible behind it while you type. The Memory-channel version of the pad is left solid as before.

**Settings drawer tidy-up.** Removed two rarely-used items — **Snap to signal** (tap-to-tune now always tunes exactly where you touch) and the **FT8 sync lines** diagnostic — and moved **Band-plan region** directly under the Callsign & Grid button (its "Auto" setting is derived from your grid square, so they belong together). Also closed an empty gap that sat between Flat Spectrum and Presets.

### Shipped in v0.19.5 — 2026-07-04 UTC

Headline: **AM mode and Antenna Tune for QMX firmware 1_04_002** (field-verified on a real QMX+). Plus a round of interaction polish across the panadapter and two real bug fixes — including a crash on leaving FT8 mode.

**AM mode + Antenna Tune (QMX 1_04+ firmware only).** If your QMX/QMX+ runs the 1_04 beta firmware (reported over CAT), two new controls appear:
- **AM** is now selectable from the touch mode popup and the web UI mode dropdown.
- **Antenna Tune** — a dedicated window (from the settings drawer) that puts the radio into SWR Tune mode with a live SWR/power readout, and cleanly returns to your previous mode when you stop. It keys the radio continuously while active, so it gets a deliberate Start/Stop window (with a 60-second safety auto-timeout) rather than one-tap access.

Both are **invisible on the current 1_03_002 firmware** — they only appear when the connected radio reports 1_04 or newer, so there's zero change for everyone on the stable firmware. (AM has a single fixed receive filter on the QMX side; see the note at the end of this entry.)

**FT8 mode-exit crash fixed.** Leaving FT8 mode could occasionally reboot the Tab5 (a genuine crash, caught on a serial capture). The dual-core FT8 decoder has a helper running on the second CPU; on exit, the main decoder was tearing down the shared workspace after only a fixed short delay instead of waiting for the helper to actually finish, so the helper could briefly read memory that had just been freed. It now waits for the helper to fully stop first. If you saw a reboot when switching out of FT8, this was very likely it.

**WiFi on/off actually works now, and stops forgetting your password.** The WiFi on/off control (now an icon button inside the WiFi setup window) took effect only on the next reboot, so toggling it appeared to do nothing. It now applies immediately — off disconnects and stays off, on reconnects right away. Separately, the WiFi window used to blank the password field every time it opened, so pressing Save re-saved an *empty* password and the radio then couldn't rejoin a secured network. The field now pre-fills your stored password (masked), and Save respects the on/off toggle instead of always forcing a reconnect.

**FT8/FT4 remembers its frequency.** FT8 mode now keeps its own frequency across reboots and across switching back and forth to the panadapter, instead of sometimes opening on whatever unrelated frequency the panadapter was last on. Picking any FT8 or FT4 band preset saves it; a fresh boot into FT8 returns to that frequency (default 14.074 MHz).

**Band picker shows all bands at once.** On radios with many configured bands (QMX+), the band list is now laid out in two side-by-side columns so every band is visible without scrolling. A spurious "11m" entry that some radios report but don't actually have is now filtered out.

**Band-plan strip improvements.** The current-position indicator is now a framed, see-through window showing exactly the slice of the band on screen — drag it along the strip to tune, and the centre now always lands on a whole kHz. The 6 m band, which previously showed a blank strip, now has its band-plan segments. A tiny finger movement on lift no longer nudges the frequency.

**Point-to-tune is steadier.** Tapping/dragging on the spectrum or waterfall to tune now commits exactly where the cyan cursor last settled, ignoring the small finger-jump that happens as you lift off. The cyan guide line now also runs cleanly through the waterfall (following your finger, with no leftover trail) and stays glued to the spectrum line above it.

**Settings drawer sliders.** Sliders now respond only when you grab the knob, so a swipe up/down over a slider scrolls the drawer instead of accidentally moving the slider. Sliders pushed fully to one end now show the whole knob instead of clipping half of it. The **Settings** heading is always visible at the top when the drawer opens (it could previously open scrolled part-way down, looking empty). The **WiFi setup** button now closes the drawer when opened, matching the other full-screen windows.

**Memory recall in FT8/FT4.** Memory channels that aren't in the DiGi (data) mode are now greyed out and can't be recalled while you're in FT8/FT4 — recalling one would have knocked the radio out of data mode. They can still be edited and rearranged.

**FT4 no longer shows a false "stuck" message on a quiet band.** In FT4 mode a status pop-up reading "FT8 stuck — resetting audio" could appear when nothing was being decoded. Two problems, both fixed: it said "FT8" even in FT4, and the watchdog behind it (which resets the audio pipeline only after a long run with candidates but zero decodes) triggered after just ~60 s in FT4 versus ~120 s in FT8. Because FT4 is far less populated than FT8, an empty decode list is routine there, so it was crying wolf on a merely quiet band. It now waits the same ~2 minutes in both modes and names the correct mode. (Reported by Samuel W7STF.)

**Antenna Tune window.** The AM-mode and SWR-Tune support added in the previous update got its interface finalised: Antenna Tune is now its own window (opened from the settings drawer) with a bigger title and a live SWR/power readout, and the transient "transmitting"/"exited" pop-ups were removed since the on-screen state already makes it obvious.

**Documentation:** confirmed and recorded that AM mode has no selectable receive bandwidth — the QMX firmware uses one fixed wide filter for AM (and digital modes), so the "3.2 kHz" shown in AM is simply what the radio reports, not something adjustable. Only SSB and CW have selectable filter widths.

---

### Shipped in v0.20.0 — 2026-07-10 UTC

Headline: **a big robustness pass.** This release is mostly about making the device *stay up* — the WiFi drop-out, the screen freeze on opening a window, and the radio-link hiccups that field reports kept hitting are all now fixed or self-healing. On top of that: a decision to pause FT4, a decision to keep the web UI out of the way while FT8 is running, and a batch of interface, band, memory and battery improvements.

#### Reliability — the headline

**WiFi no longer dies until you reboot.** The long-standing "WiFi stops after a few minutes (FT8 and CAT keep working), and only a power-cycle brings it back" fault is fixed. It was a low-level lock-up in the link to the WiFi co-processor: once a certain oversized data burst arrived, the driver gave up on it and got stuck repeating the same failure forever. The link now recovers from that condition automatically (it drops one packet, which TCP simply re-sends) instead of wedging. Verified on hardware — the recovery fired during a live session and WiFi carried on without a blip. This affects everyone who uses the web UI or QRZ/eQSL upload.

**Opening a window no longer freezes the device.** Opening the ADIF log, CQ editor, Filter, or Sync-Time windows could occasionally hard-freeze the whole Tab5 — display, touch, and USB all dead, needing a power-cycle. It was traced (via a crash-log capture) to the faint on-screen operator watermark, which forced an expensive redraw whenever the screen fully repainted. The watermark is now drawn a cheaper way; it looks identical, and the freeze is gone.

**The radio-control (CAT) link rides out USB glitches.** A brief USB hiccup used to be able to kill the CAT link for the rest of the session (frequency/mode readout would freeze). It now retries and recovers instead of giving up, and only tears down on a genuine radio disconnect.

**The web UI stays out of FT8's way.** When you switch to FT8/FT4, the browser now pauses the live spectrum/waterfall stream and shows the log and upload controls instead — the streaming was competing with FT8 for the radio link and CPU. The streaming task was also de-prioritised so it can never interrupt audio capture. Net effect: steadier FT8 decoding and a more stable WiFi link while operating digital modes.

**SD card handling reworked for stability.** The microSD card now runs on its own dedicated bus instead of sharing one with WiFi, which removes a whole class of SD-vs-WiFi conflicts and frees up scarce memory. The automatic SD backup (mirroring your log/config to the card) is **currently disabled** — with WiFi now recoverable it's safe from *that* angle, but a live test showed the card being mounted squeezes memory enough to hurt FT8 decoding, so it stays off until that cost is reduced. Your log and settings are unaffected — they always live in the device's own storage; only the extra copy-to-card is paused.

**A dead FT8 capture task now restarts itself,** closing a gap where a fast Panadapter↔FT8 switch could leave FT8 running with nothing decoding behind it. And the web server is hardened against browser request pile-ups that could jam it.

#### FT8

**Decode timing fixed.** Each 15-second slot's recording is now anchored to the exact UTC boundary instead of starting slightly late, so the beginning of every signal (the part the decoder locks onto) is no longer clipped.

**Pile-up list.** Stations that answer you while you're mid-QSO used to vanish from the list once they stopped transmitting. They're now collected in a tappable "Pileup" list — tap a caller to work them, or tap ✕ to dismiss. The ADIF-log button turns into the Pileup button (different colour) whenever anyone's waiting.

**"Skip TX1" option** (Filter window) — start a pounce by sending your signal report straight away for a quicker QSO, with automatic fallback to the normal grid exchange if needed.

**Filter window polish** — wider spacing between the checkboxes (easier to tap just one) and the panel no longer runs off the bottom of the screen.

#### FT4 — paused

**FT4 is temporarily switched off in this release.** It was running the device out of memory and crashing. Disabling it keeps things stable and is fully reversible; FT8 is unaffected. FT4 will return once its memory use is brought under control.

#### Bands & tuning

- **11 m / CB band** support for QMX+ (band label, band picker, band-plan strip, and per-band frequency memory all handle it now).
- **Band-picker fix:** selecting a band now snaps to the nearest band centre, so 10 m and 11 m (which are close together) no longer get confused for each other.

#### On-device interface

- **Smooth backlight fade-in at boot** instead of a hard flash-on.
- **"Turn on / reboot your QMX" full-screen prompt** while the radio isn't connected yet, so a blank-looking screen at power-up is self-explanatory.
- **Memory channels overhaul:** the grid now ships with a few example channels so it isn't 32 blank cells on first use; a one-time ~10-second interactive tour shows that channels can be dragged and deleted; and there's a new **drag-to-wastebin** delete gesture.

#### Web UI (browser)

- **Whole-band plan strip** with colour-coded CW/Digi/Phone segments, a draggable "visible window" you can drag or tap to retune, and a VFO marker — mirroring the strip on the Tab5 itself.
- **Draggable divider** between the spectrum and waterfall (your split is remembered).
- **Screenshots now capture open pop-ups** (band/mode dropdowns), not just the base screen.
- **Frequency keypad**: tap the VFO to open it, drag it around by its title bar, standard 10-key digit layout, and no more screen-dimming behind it.
- **Fixes:** the centre frequency label no longer drifts off the true VFO; the flat-mode dB scale now matches the device exactly; the AM passband is drawn centred; the band dropdown reacts to a single click; and the FT8-mode notice text is now readable.

#### Battery

- **Battery-care charge limit** — optionally stop charging at a set percentage (default 80 %) to extend pack life.
- **Accurate charge percentage while charging** — the reading no longer jumps around, and the charge limit no longer sticks early or oscillates, now that the voltage rise under charging current is compensated for.

#### Under the hood

- The ADIF log viewer opens much faster (it was re-reading the whole file once per visible row).
- The developer resource-monitor overlay was removed from the settings drawer (it was only ever useful for debugging).

---

### Shipped in v0.20.1 — 2026-07-10 UTC

Hot-fix for a crash introduced in v0.20.0 — **everyone on v0.20.0 should update.**

**Fixed: the Tab5 rebooted every time you pounced a station.** The Skip-TX1 feature added in v0.20.0 put an ~11 KB scratch table on the stack inside the QSO-start routine, which runs on the display task's small (~8 KB) stack when you confirm a pounce — so it overflowed and triggered a "Stack protection fault" reboot on **every** pounce, whether or not you had Skip-TX1 switched on. The scratch table now lives in PSRAM instead. Pouncing (and Skip-TX1) work normally again — verified on-air. Reported by Dirk DK7CVD; reproduced and fixed the same day.

Nothing else changed from v0.20.0.

---

### Shipped in v0.21.0 — 2026-07-13 UTC

**FT4 is back**, the FT8/FT4 screen runs cooler, a nasty display glitch is gone, and QRZ uploads no longer get stuck.

#### FT4 returns

- **FT4 mode is re-enabled.** It was temporarily removed in v0.19.x because its faster 7.5-second cadence starved the processor on this hardware and could crash. The root cause is now fixed (see below), and FT4 has been verified end-to-end: it decodes every slot, and full FT4 *and* FT8 contacts were completed, logged, and uploaded during testing.

#### Runs cooler in FT8/FT4

- **The panadapter no longer draws itself while you're on the FT8/FT4 screen.** The spectrum and waterfall were still being rendered and rotated ~30 times a second even though the FT8 screen completely covers them — pure wasted work on the busiest processor core. Stopping it freed a large amount of headroom (the core went from nearly saturated to mostly idle in FT8/FT4 mode), which is exactly what let FT4 come back. The S-meter in the FT8 top bar keeps updating as before.

#### Display glitch fixed

- **Fixed: a full-screen flash ("blink to blank and back") that appeared every 15 seconds to a couple of minutes, mostly in FT4.** Two internal 10-second housekeeping tasks briefly blocked interrupts long enough to make the display controller drop a single frame. They've been rewritten to do their work without that stall. Verified: 10+ minutes of FT4 with zero flashes.

#### Logging

- **QRZ upload no longer gets stuck on already-uploaded contacts.** If a contact was already in your QRZ logbook, the upload used to stop dead at that record and never reach the newer contacts behind it. It now skips duplicates and continues, so newly logged contacts always get through. (Genuine errors like a bad API key still stop the batch, as before.)

#### Maintenance & recovery

- **New: reset settings from the web page**, without needing a computer or flashing tool. Two scoped choices — reset just the app settings, or just the Wi-Fi/network state — each with a confirmation step. Useful for clearing a stuck configuration in the field.
- **The QMX's VOX is now switched off automatically** when the panadapter connects, the same way IQ mode is set up at link time — one less thing to configure on the radio.

## v1.0.0 — 2026-07-16 — The 1.0: a complete standalone FT8 station

**The beta label is gone.** Every v1.0 release gate is met: the QMX Panadapter is now a
complete, self-contained FT8/FT4 station — receive, transmit, auto-QSO, logging, and
upload to **all three major logbooks (QRZ, eQSL, and now LoTW)** — with no PC in the loop.
33 commits since v0.21.0.

#### LoTW upload — the final v1.0 gate (live-verified)

- **On-device TQ8 signing + upload to ARRL Logbook of the World**. Each QSO is
  RSA-SHA1-signed with your own LoTW callsign certificate and uploaded directly to
  lotw.arrl.org — no TQSL program, no PC. The TQ8 format was reverse-verified against
  tqsllib's actual source code (the ARRL help pages are wrong in places), with a
  host-side verification harness (`test/lotw_harness.c`).
- **Guided 2-page web setup**: step-by-step TQSL certificate export instructions (with a
  button straight to ARRL's own how-to page), then a browser-side .p12 import — the
  certificate passphrase never reaches the device (parsed in-browser). Certificate
  renewal: Ctrl-click the LoTW button to re-run setup.
- **Live-verified 2026-07-14**: a real TQSL certificate imported, 22 QSOs signed
  on-device and accepted by lotw.arrl.org.
- Importing a (new) certificate rewinds the upload cursor so the whole log is re-signed
  under the new key (server-side duplicates are harmless).

#### FT8/FT4 exchange quality — the double-send is dead (field-verified on air)

- **Hold-for-decode TX gate**: when a reply is due at the slot boundary but the previous
  slot's decode is still in flight, the burst holds ~1.7 s for the fresh reply instead of
  re-firing the stale message. The "every message sent twice" behaviour that doubled QSO
  duration is gone. Field-verified across ~20 live cycles and multiple QSOs.
- **Nonstandard-callsign support**: special/compound calls (`YR50NADIA`, `PJ4/...`) no
  longer decode as `<...>` once heard in full, and their answers to your CQ are now
  recognized. Verified live.
- **RST_RCVD finally logged correctly in CQ runs**: the partner's numeric roger
  (`R-06`) is their measurement of *your* signal — it is now captured as RST_RCVD
  instead of logging the 599 placeholder.
- **Broken QSOs can be resumed**: if a partner fades mid-exchange and the machine gives
  up, a 5-minute resume record lets the exchange continue where it stopped — either
  automatically when they are heard calling you again, or by re-pouncing their row. No
  more starting over from grid TX1.
- **Decode list behaviour during CQ runs**: stations on your own TX slot parity (which
  you physically cannot hear while transmitting) no longer age out mid-run — and are
  hidden from the list while the run is active, returning the moment it ends. The
  "list suddenly empties a minute into my CQ" effect is gone. The stale window widened
  60 → 120 s for less churn on marginal signals.
- **Pileup replies send a signal report** (report-first, correct for the CQ-side role)
  instead of a grid TX1 (Ken KF0AYY field report).
- CQ presets with accidental leading/trailing whitespace no longer break encoding.

#### ADIF log management on the device

- **Today/All filter** in the log viewer with a **POTA activation counter** — the title
  turns green at 10 QSOs today ("park is open"). Opens on Today; falls back to All when
  today is empty.
- **Single-record delete**: long-press a QSO row, drag to the right line, release →
  Delete/Cancel. For duplicates and botched entries. Deletion keeps the QRZ/eQSL/LoTW
  upload cursors consistent, rebuilds the worked-before cache, and re-mirrors to SD.

#### Display sleep (Samuel W7STF)

- Idle timeout (off/1/2/5/10/30 min) turns the backlight off — everything else (FT8,
  CAT, WiFi, web UI) keeps running. A tap wakes the display (and is swallowed — it
  cannot tune or press anything underneath); a **two-finger double-tap blanks
  immediately**. The big battery win for web-UI-only and unattended use.

#### Settings drawer & Tab5 UI

- **Drawer regrouped**: device/setup items at the top (Flip 180° / Display sleep /
  Battery care / Display brightness / Antenna Tune / WiFi setup / Callsign & Grid /
  Band-plan region), display-tuning controls below with dB Range directly under
  Presets. Frozen drawer header, bigger checkbox hit areas.
- The Antenna Tune slot (1_04+ firmware only) now closes completely on 1_03 firmware —
  no more button-sized hole above WiFi setup — and reopens in place when a 1_04 QMX
  connects.
- Spectrum right-edge scale labels (dBm and flat +dB) stay fully visible — the
  top/bottom tick labels were half hidden at narrow dB ranges.
- dB Range/Alpha drawer sliders now initialise from the stored values (they used to
  show defaults and could clobber each other); waterfall/charge/flip settings included
  in the config export.

#### Web UI

- **Bottom bar decluttered into menus**: QSO Logs (n) / Files / Miscellaneous popup
  menus replace ~11 flat buttons. Tab5 screenshot lives under Miscellaneous.
- LoTW setup pauses the spectrum stream so its one-time 73 KB library fetch cannot
  stall the web server on a weak link; WebSocket sends are capped at 400 ms so a
  congested link can no longer freeze the whole web UI for seconds.
- Flat-spectrum (F) toggle persists across page reloads; battery voltage shown as
  "(8.0V)".

#### Stability

- **USB bulk-error reboot fixed** (IDF patch #4): a transient USB transaction error on
  the CAT pipe could assert-reboot the whole device (`hcd_dwc.c:2406`, serial-captured
  live). The pinned IDF is patched to report a failed transfer instead — the CAT poll
  simply retries. Builders: run `tools/patches/apply_hcd_bulk_error_recovery.ps1` after
  any IDF reinstall (the 4th standing patch script).

#### Notes for testers

- The broken-QSO resume and CQ-run parity hiding shipped after bench verification but
  before extended on-air soak — reports welcome.
- Web-audio streaming (listen to the receiver in your browser — Sam W7STF's request) is
  implemented and working on the bench but deliberately held out of v1.0.0 on a
  development branch pending quality tuning and an overnight soak — it will follow in a
  v1.1.x release.

## v1.0.1 — 2026-07-17 — Pounce report fix

A point release fixing one bug reported within hours of v1.0.0 going out.

- **When answering another station's CQ, the signal report you send back is now your own measurement of their signal** — not an echo of the report they sent you. On v1.0.0, if a station you were receiving at −4 gave you a −10, the reply went out as `R-10` regardless of how strong they actually were; it now correctly sends `R-04`. (Reported independently by Steve N0SZ and Jonathan KN6LFB.) The "Skip TX1" quick-pounce path was already correct — this only affected the normal grid-first pounce. Your received report is still logged correctly as RST_RCVD; only the transmitted report was wrong.

Everything else is identical to v1.0.0.

## v1.1.0 — 2026-07-19 — FT8 decode collapse solved + SD station backup

The headline is a years-old mystery finally root-caused and killed, plus the microSD card promoted from shelved to a full grab-and-go station backup.

**FT8 decode — every slot now decodes like the first (#51).** The long-standing "the first FT8 slots hear 60+ stations, then it collapses to a fraction" behaviour is fixed. Root cause: the USB isochronous audio pipeline queued only **9 ms** of transfers (an untouched driver default), so every post-decode processing burst starved the pipe and **~170–350 ms of the QMX's audio was lost at the USB wire every slot** — with zero error status, invisible to every software counter. That hole clipped the opening sync of every signal, so weak decodes died and the yield sagged; only the very first slots (before any processing burst had happened) were pristine. Fixed by queuing 320 ms of audio. Measured result: **sustained ~16 unique decodes per slot, indefinitely** (previously ~6 steady-state), with no collapse. Belt-and-suspenders hardening shipped alongside (1 s driver audio buffer, higher audio-task priority, a now-visible+counted overflow warning), and FT8 weak-signal decoding was deepened (LDPC iterations restored 15→30 now that a separate timing constraint no longer needs them low) for a further ~⅓ more decodes.

**microSD — full station backup (re-enabled + expanded).** The auto-archive, previously shelved (it was wrongly blamed for the FT8 collapse above — same root cause), is back and now mirrors your **whole station** to the card: the ADIF QSO log, a full config export (settings + memory channels), your **LoTW signing certificate + key**, the diagnostic log, and a self-describing `README.txt`. A genuine PC-free POTA/SOTA backup — pop the card into any computer to back up or move your setup. A plain **FAT32 32 GB** card needs no special handling. (The card holds credentials in clear text, as any restorable backup must — keep it physically secure; the on-card README says so.)

**GPS time sync — automatic, and more precise.** The manual "QMX has GPS" toggle is gone; a GPS-disciplined QMX is now **detected automatically** (by comparing its second-tick against SNTP) and the clock **phase-locks to the GPS second boundary (~10 ms)** rather than a coarse whole-second set. The bottom-bar clock shows `UTC(GPS)` when GPS is the active source, and reflects the source *currently* in charge (`UTC(GPS)/UTC(NTP)/UTC(FT8)/UTC(FT4)`). FT8-derived time sync is now correctly an **offline fallback only** — it's ignored while SNTP/GPS is authoritative (the FT8 slot offset is receive-audio latency, not a clock error). A DT-follow-partner refinement shifts transmit onto a significantly off-time partner's beat during a QSO.

**UI & navigation.**

- **Band-plan drag from the bottom bar** — grab the band-plan slider handle anywhere along the bottom status bar and drag sideways to retune (a much taller target than the thin strip); a vertical up-swipe there still opens memory channels.
- **ADIF log viewer no longer crashes on larger logs** — a real fault when the log grew (~40 QSOs) is fixed by enlarging the LVGL object pool; the viewer now shows ~11 rows and scrolls, with the Close button always on-screen.
- **Settings drawer polish** — equal spacing between the Antenna Tune / WiFi / Callsign buttons (and the FT8-mode dead-gap removed); all sliders align flush-left with the buttons and the knob sits inside the track edge at maximum.
- **FT4 confirmed solid with the SD card mounted** — the tightest-heap mode decodes without collapse.

**Other fixes.** QRZ upload no longer displays "undefined QSOs uploaded" (a display-only count bug). Documentation across the manual + README corrected for all of the above (the microSD "disabled" notes, the removed GPS toggle, the new bottom-bar band-plan drag).

## v1.2.0 — 2026-07-20 — On-device User Manual

**Headline: a built-in User Manual.** The full tab5.lav.dk documentation now reads on the Tab5 itself — open the Settings drawer and tap **User Manual**. It's a dedicated markdown reader (not a web browser — there's no HTML engine on this hardware): it fetches the *same* source markdown that builds the docs website over HTTPS, caches it, and renders it natively with headings, **bold** (shown in colour, since the font has no bold face), lists, tables, code blocks and quotes. A **Contents** page lays the whole guide out in two newspaper-style columns (sections kept intact) with **drag-to-pick** — slide your finger down the list and a highlight bar tracks it; lift to open that page. **Back** walks your page history, **Exit** leaves the manual.

- **Reads the live docs** — one source of truth. Whatever you publish to tab5.lav.dk is what the Tab5 shows; the layout follows the site's nav structure automatically.
- **microSD "Save offline"** — with a card in the slot, one tap mirrors the whole manual to the card so it reads with no internet at all (POTA/SOTA); the button then shows "Saved offline". Reads from WiFi when online, the card when offline.
- **Automatic update check** — the reader checks GitHub for newer firmware releases (pre-releases included) and shows an "update available" banner; a static `latest.json` on tab5.lav.dk is a fallback. It only informs — flashing stays a deliberate act.
- **Docs pipeline** — a small mkdocs build hook publishes the raw `.md` tree + a `toc.json` (from the nav) + `latest.json` alongside the built site, carried by the normal FTP; no second copy of the docs to maintain.

**Also in v1.2.0:**

- **FT8 pileup fix (Dirk DK7CVD):** a station stayed in the pileup list after you'd already worked them — including the nice case where they answer late, cycles after a time-out. The completed call is now dropped from the pileup at QSO completion, and a worked-before check stops a trailing 73/RR73 (or a late reply) from putting them back.

Navigation is otherwise unchanged: the left-edge swipe is still the plain Panadapter ↔ FT8 toggle — the manual is a drawer destination, not part of the swipe stack.

## v1.3.0 — 2026-07-23 — Intelligent Transmit, faster replies, a real practice simulator

This release is built around field feedback from **Roy KI0ER** (groups.io) — smarter manual FT8 operation and faster reply timing — plus a completely overhauled practice simulator, a USB mouse, and a web file browser for the microSD card.

**Intelligent Transmit (the headline).** Tapping a decoded row's **Transmit** now sends the correct *next* message for that station, derived from what they last sent — exactly like a WSJT-X double-click: their CQ → your grid (or your report with Skip-TX1 on, which the manual path now honours too), their grid → your report, their report → `R`+your report, their `R`-report → `RR73`, their `RR73`/`73` → `73`. The report is always **your live measurement of them**, never an echo. **Auto Pounce** appears on any first-reply (including report-first pileup rows); mid-QSO rows get Transmit only. And a fully hand-stepped QSO is now a *real* QSO: sending your manual `RR73`/`73` **logs it to ADIF** (it previously vanished — no log entry, and the partner's trailing 73 haunted the pileup), the partner shows the amber "working" highlight while you step, and they're kept out of your own pileup mid-exchange.

**Reply timing.** The mid-slot reply window widened 2.5 → 2.8 s (the decoder's practical DT ceiling), and a merely-ARMED hand reply now also rides the early-decode cut — so a manual exchange lands on the beat instead of a cycle late. A subtle real bug fell out of testing: a pounce whose first message fired mid-slot kept its "don't scan yet" gate at the *predicted* slot up to 30 s later and discarded the partner's prompt reply — every exchange step repeated once for nothing. Fixed.

**Full cold-pounce — "Fast pounce (early decode)", new toggle, default ON.** Decodes now surface *before* the slot boundary during plain monitoring (WSJT-X style), so answering a fresh CQ can transmit **in the very next slot** instead of waiting a full cycle. ⚠️ **Honest caveat: this specific feature has not yet been A/B-verified on a live band** (no antenna at the development QTH until mid-August). The trade-off is known in principle — capture stops ~1.8 s early, so a *late-transmitting* station's tail can be clipped and its decode lost. If your decodes-per-slot drop noticeably with it ON, **turn it off** (FT8 settings drawer, under "Distance in miles") and please report what you saw — your before/after numbers are exactly the field data we need.

**Pileup / ADIF-log lockout fixed (Roy's report).** While the button shows "Pileup" the on-device ADIF log was unreachable. Now: short-press opens whatever is timely (pileup viewer / log), **long-press always opens the ADIF log**, and a one-time hint teaches the gesture when the button first flips. Pileup behaviour is also now *consistent* with your filters: worked-before stations are excluded from the pileup only when "Exclude worked before" is checked (matching whether the machine would answer them), a just-completed contact's trailing 73 is grace-period-filtered, and **Auto-work pileup** now also starts draining when checked mid-session with callers already waiting (previously only on QSO completion).

**User Manual on a fresh boot.** Opening the manual before WiFi has associated now shows "Waiting for WiFi…" and proceeds when it connects — it no longer demands a reboot.

**FT8 Simulation Mode — now a real practice band.** The simulator was rebuilt end-to-end and **no longer needs the QMX at all** (no radio, no antenna, zero RF — the TX interlock is unchanged):

- **6 phantom stations** (3 US, 3 DX) instead of 2; **4 answer your CQ in the same slot** — a genuine pileup for practicing the pileup tools.
- Phantoms behave like real operators: they **repeat each message every cycle (up to 4×) until you respond**, then give up and go back to CQing; a phantom you're working stops CQing; a worked phantom stops answering your CQs for the session.
- They reply to **whatever you actually transmitted** — auto QSOs, Auto Pounce, and fully manual step-by-step Transmit all get answered correctly.
- The **Fast pounce toggle is honoured in sim**: replies surface just before the boundary with it ON, and after the boundary (with matching slower consumption) when OFF — you can *see* what the toggle does.
- Re-entering FT8 mode clears the phantom decode rows and pileup for a fresh session, and the "connect your QMX" prompt stays hidden while simulating.
- **"Delete test QSOs"** — practice contacts log like real ones (deliberately: it exercises the whole logging path). The ADIF viewer now shows a **"Del N test"** button *only when* simulation records exist (they're recognizable by their missing frequency); two taps wipes them all. Operators who never simulate never see it.

**USB mouse support.** Plug a USB mouse into the Tab5's USB-A port and a cursor appears — clicks drive every menu, button and drawer. **Limitation:** the mouse and the QMX can't share the port simultaneously (a USB hub needs a Transaction Translator the ESP-IDF USB host doesn't implement), so this is for setup, log review, and manual reading with the radio unplugged. Bluetooth mouse support is the eventual path to mouse-while-operating.

**Web microSD file browser.** The web UI's bottom bar gained **Files → SD Files** — browse the microSD card from any computer's browser: download your logs and config, upload files, delete — without pulling the card. All card access respects the same SD/WiFi coexistence discipline as the auto-archive.

**Filter modal layout.** Save / Cancel / Sync Time moved to a tidy stack at the top right; the unattended-TX warning moved out from under the ARRL Field Day row into clear space by the Auto-work pileup option.

**Also fixed en route:** worked-before checks with an unreadable frequency (no CAT) no longer silently pass everyone; the FT8 engine no longer requires a connected QMX just to run its slot loop in simulation.

#### Notes for testers

- **Fast pounce (cold-pounce early decode) ships on-air-untested** — see the caveat above. The toggle is your safety valve; reports with decode-per-slot numbers (ON vs OFF, same band/time) are gold.
- A single unexplained heap-assert reboot (`tlsf_free` double-free, ~28 s after boot) was observed **once** during this release's bench testing and never reproduced. If your Tab5 spontaneously reboots shortly after power-on, please grab the saved diagnostic log (web UI → "Diag(saved) ↓") and report it.

## v1.3.1 — 2026-07-24 — DT + HZ columns, UI polish, diagnostics fix

A small follow-up release: two decode-list columns requested by Roy KI0ER the day v1.3.0 shipped, a batch of visual alignment work, and a diagnostics fix reported (with root-cause analysis) by Paul VE3PIK.

**Decode list: DT and HZ columns (Roy KI0ER).** Two new columns after SNR:

- **DT** — the station's slot-timing offset in seconds, shown relative to the band as a whole, so an on-time station reads ~0.0 and an off-time one shows its true offset (the same at-a-glance number WSJT-X users watch).
- **HZ** — the station's audio tone, i.e. where it sits in the FT8 passband. (Your own transmit tone is shown in the TX confirmation dialog, and the firmware picks a clear tone automatically.)

The width comes from the country column: full entity names are replaced by **3-letter codes** (ISO alpha-3 where the entity has one — USA, DEU, JPN — and a recognizable tag for ham-only entities like HAW or SAR). SL, CALL and MESSAGE keep their positions; KM/MI, BRG and HRD remain.

**Diagnostics: the boot log's "TAB5 BSP INFO" block now reports the hardware that was actually detected** (Paul VE3PIK, with the fix approach). It used to identify the touch controller by a bare I2C address probe — but ST7121 and ST7123 share the same address, so the block said "ST7123" on every ST7121 unit, contradicting the driver's own correct detection two lines earlier in the same log. It now reports the driver's cached detection result (and the older GT911 variant's panel is named ST7703, consistently with the rest of the firmware).

**UI polish:**

- The breathing "Now turn on or reboot your QMX/+" prompt no longer overlaps the FT8 screen's left pane (position is now mode-aware: offset right in FT8, centered in Panadapter).
- FT8 left pane aligned to a uniform grid: all boxes share the same right edge, equal 8 px spacing between the TX/Filter/Call-CQ buttons, and the same corner radius throughout.
- Settings drawer cleanup: dropdowns are sized to their content (no more full-width white bars) with a light-grey background, slider tracks are half as thick (knob unchanged), and the Display section header is gone — the label now reads "Display brightness".

#### Notes for testers

- The v1.3.0 notes still apply: **Fast pounce (early decode)** remains on-air-unverified — ON/OFF decodes-per-slot comparisons are welcome — and the one-off boot-time reboot is still being watched for.

## v1.3.2 — 2026-07-26 — PSK Reporter, grid-square fix, the manual built in

Three things worth your attention in this one: your QSOs get their grid squares back, the Tab5 now contributes reception reports to PSK Reporter (**on by default** — see below), and the user manual is built into the firmware so it works with no WiFi and no SD card at all.

### Grid squares are logged again (John W5JSS)

**Almost every logged QSO was missing its `GRIDSQUARE` field.** John measured 5 of 60 on v1.0.1, and it was unchanged through v1.3.1. The decode table stored each station's grid correctly from their CQ, then wiped it again on the *next* message from that station — because a report, `R`-report, `RR73` or `73` carries no grid, and the code overwrote the stored grid with the empty one instead of keeping what it had. By the time a QSO completed and the log entry was built, the grid was gone.

Confirmed on the operator's own log: 5 of 34 records had a grid before the fix, and both test QSOs after it logged theirs correctly. This affects the ADIF log and everything built from it — LoTW, QRZ and eQSL uploads, and the decode list's KM/MI and BRG columns. **Previously logged QSOs are not retro-fixed**; new ones are correct.

### PSK Reporter spotting — ON by default

The Tab5 now reports the stations it decodes to [PSK Reporter](https://pskreporter.info), the same as WSJT-X does, so you appear on the map as a monitoring station and other operators can see where they were heard.

**What is sent:** your callsign and grid square, plus for each station you decode — their callsign, their grid (if it was in the message), the frequency, the signal report, and the mode. Batched and sent at most once every five minutes. **Nothing is transmitted on the air**; this is an internet report only.

**To turn it off:** FT8 settings drawer → uncheck **"Report to PSK Reporter"**. It also does nothing at all unless your callsign *and* grid are set, and it is disabled outright in simulation mode so practice contacts never reach the public map.

Two problems were found and fixed before release, both of which would have been invisible in normal use because PSK Reporter never acknowledges anything:

- A callsign the decoder could not fully resolve (shown as `...` in the decode list) would have been published to the public database as a literal callsign. It is now rejected, as are over-long callsigns that would otherwise have been truncated into somebody else's call.
- The report packet violated the IPFIX padding rule in a way that depended on the *lengths* of your callsign, grid and firmware version — so roughly a quarter of stations would have had their reports silently ignored or mis-parsed, and the rest would have worked fine. Found by decoding the bytes the hardware actually emits with an independent parser (`test/psk_harness.c`), not by reading the code.

**Confirmed working in the field (2026-07-27):** "QMX Panadapter v1.3.2" now appears under "Software in use" at `pskreporter.info/cgi-bin/pskstats.pl`, with reports arriving from six stations — BD4AHS, KI0ER, VE3OFA, W5JSS, W5NR and W7STF. The collector accepts our reports; nothing further is outstanding here. FT4 spots are reported as well as FT8.

Two things worth knowing if yours seems not to work. **The first report is sent 5–5½ minutes after switching on**, so a short trial shows nothing and looks like a failure. And PSK Reporter never acknowledges a report, so the "Software in use" page is the only place the truth shows — third-party dashboards built on top of PSK Reporter do not always display spots that the collector did in fact accept, which is what led one operator to think reporting was broken when his spots were arriving normally.

### The user manual is now built into the firmware

Settings drawer → **User Manual** works immediately, always: no WiFi, no SD card, no download, no waiting, on the very first boot. The whole manual ships inside the firmware image (~136 KB), so it also can never describe a different version than the one you are running.

The green **"Save offline"** button is **gone**, along with downloading the manual and copying it to the SD card — none of which is needed any more, and all of which could fail. If you had previously saved the manual to a card, that copy is simply ignored; you can delete `/qmx-panadapter/manual/` from the card if you want the space back.

### microSD backup: what gets written, and when

Behaviour here is now explicit rather than best-effort, because on this hardware the SD card and WiFi cannot reliably share the bus:

- **WiFi off** (the POTA/SOTA case) — continuous mirroring, exactly as before. Verified running clean for the full length of a soak with no errors.
- **WiFi on** — one complete backup per start-up. Your QSO log, config, and LoTW certificate and key are all on the card within about five seconds of switching on; QSOs made later in that session reach the card at the next start-up.

The bottom-bar **SD dot** now has two states: **green** while mirroring continuously, **yellow** once the start-up backup is done and mirroring has stopped. The card's own `README.txt` explains this too.

**Insert the card before switching on.** A card pushed in later is not picked up until the next start-up.

This also removed a real hazard: previously the card was torn down at an unpredictable moment mid-write, with the log file still open — which is exactly how FAT directory entries get corrupted. The Tab5 now closes its files and steps back deliberately instead.

### FT8 operating

**Grey-listing for stations that never answer (Roy KI0ER, opt-in).** Enable **"Allow grey-listing"** in the FT8 Filter modal and any station that times out two pounces in a row is set aside: the robot and Auto-work-pileup skip it, its row turns violet, and tapping it offers to clear it rather than opening the TX dialog. Off by default; the list is forgotten at power-off.

**Pileup replies now use the same laddering as a manual Transmit.** Working a caller from the pileup builds the correct *next* message from what that station actually last sent, instead of always starting with a signal report. That fixes the lost comeback where a station answers minutes later with a report and needs `R`+report — which the old fixed path could never produce.

**The auto-answer robot now works in simulation with no QMX attached.** It was only ever ticked after a successful audio capture, so with no radio present it silently did nothing.

### Smaller fixes

- **Update check** now asks `tab5.lav.dk` before GitHub and retries once on a transient failure, instead of giving up and reporting no version information. (The site request doubles as an anonymous count of active devices — it is a plain file fetch with no identifying data.)
- **Reader:** a ≥3 s hold on the User Manual button clears the reader's caches; the header shows status inline rather than over the text.
- **UI:** settings-drawer section heights reflow correctly; the FT8 screen gained a bottom separator line.
- Boot log now reports the built-in manual's entry count and size, so a mis-packed manual is visible in a diagnostic log instead of silently showing "page not found".

#### Notes for testers

- **PSK Reporter is the one thing that genuinely needs a field check** — see above. Remember the 5½-minute delay before the first report.
- **Fast pounce (early decode)** from v1.3.0 is *still* on-air-unverified. ON/OFF decodes-per-slot comparisons on the same band and time remain the most useful report anyone can send.
- Live SD mirroring during a WiFi session is a known limitation, not a bug to report: the underlying cause is the SD and WiFi sharing a DMA controller, which is not fixed in this release. The start-up backup is unaffected.
- The one-off `tlsf_free` boot-time reboot from v1.3.0 was not seen again this cycle and is still being watched.

## v1.3.3 — 2026-07-29 — Your TX frequency, on screen and under your control

This release is almost entirely Roy KI0ER's field feedback, plus a volume control for control-panel-less QMX+ builds and a LoTW gap that was quietly costing US operators award credit.

### You can see and change your TX audio frequency (Roy KI0ER)

Until now the Tab5 picked your transmit tone for you, silently, and never told you what it chose. There was no way to read it and no way to move it. Two things follow from that: you could not tell whether you were sitting on top of somebody, and when you were, you could not get out of the way.

Both are fixed.

**Reading it.** The tone now has its own line in the TX status block, in both the "TX armed" and "Transmitting" states. The `FREQ BUSY` warning names the frequency too, so it tells you something you can act on.

**Changing it.** A new **TX nnnn Hz** button appears on the FT8 screen next to "Active: N" whenever a CQ or QSO is running. Tapping it opens a tone picker:

- A **live occupancy strip** across the whole 200-2800 Hz audio window. Green is free, red is occupied, amber is you, cyan is your QSO partner.
- **Touch and drag** along the strip to pick a slot. The bar you are holding turns grey and follows your finger, the big readout tracks it live, and it commits when you lift off.
- **-50 / +50** buttons for a nudge, and a **Find clear slot** button that scans outward from wherever you are.
- The free slots are also spelled out as numbers underneath, and the readout says in words whether the slot you have chosen is clear or occupied.
- **Apply nnnn Hz** commits it to the radio.

It applies **between** bursts and refuses while a burst is on the air, which is what Roy asked for. Slot parity is untouched, so your partner keeps tracking the exchange exactly as WSJT-X users expect when they retune mid-QSO.

One honest limitation: the strip shows **decoded stations** and their guard bands, not raw spectrum. A station too weak to decode will not show up as occupied, and grey across the whole strip means nothing has been heard yet rather than "the band is empty".

### It no longer calls a station that is busy with someone else (Roy KI0ER)

On a crowded band several people answer the same CQ and the caller picks one of them. When that was not you, the Tab5 kept calling anyway — six full-power transmissions at a station whose own decode row plainly showed it mid-exchange with somebody else — and then gave up.

Now it waits. While their last message is addressed to a third party, nothing is transmitted. When they sign off with `73` or `RR73`, or call CQ again, it picks straight back up.

The part that matters most is not the wasted battery. Giving up on a station used to **grey-list** it after two attempts, so a perfectly good, perfectly audible station could end up permanently skipped by the robot and Auto-work-pileup for no reason other than being popular. A hold no longer counts as a failed attempt, so that cannot happen. The wait is capped at about six minutes, so a station that simply disappears mid-exchange still times out normally.

### An incoming "RRR" now finishes the QSO (Roy KI0ER)

`RRR` is the older form of `RR73` and means the same thing at that point in an exchange. The Tab5 did not recognise it, so when Roy worked NH6L the two of them deadlocked — NH6L sending `KI0ER NH6L RRR` every slot, the Tab5 answering with the same signal report every slot, and the QSO only completing when Roy stepped in by hand. An `RRR` now closes the exchange exactly like `RR73`, and the next thing sent is `73`.

### QMX volume from the Tab5 (Randy N4OPI)

Randy runs a QMX+ with no control panel, which means no volume knob at all. There is now a **QMX volume** slider in the settings drawer, directly under Flip 180, in both Panadapter and FT8 modes.

The value is **in decibels — the same number the radio shows on its own LCD**, not an invented percentage. It also reads the radio back each time the drawer opens, so if you change the volume from the rig the slider follows rather than disagreeing with it.

### LoTW: US state and county (found via Paul N8HM)

Paul N8HM pointed out that ARRL's LoTW documentation is out of date and that TQSL's own source is the thing to work from — which is how this implementation was built — and offered his CardSat project as a cross-check. Comparing the two turned up a real gap on this side: **the Tab5 was not sending station state or county at all.**

For a US operator that means uploaded QSOs earned **no Worked All States and no county credit**, for them or for the stations they worked. There are now two fields for it in the LoTW setup page. Fill them in if your TQSL station location has them; the county is the name on its own, not `ST,Name`.

Two details worth knowing:

- Adding them does **not** re-upload your log. The upload position now only resets when the certificate itself actually changes, so a two-field edit no longer re-sends everything.
- Everyone outside the US is unaffected, and existing signatures are unchanged.

Verified against the worked example in CardSat's own format notes, which came from a QSO LoTW accepted and posted — so the field ordering is checked against something external, not just against itself.

### Fixes

- **The "decode my partner's reply first" optimisation had been aimed at the wrong frequency since v0.18.4.** It was pointed at *our own* transmit tone instead of the partner's. Because a pounce deliberately transmits on a clear slot away from the station being called, those are two different frequencies — measured here as 250 Hz and 750 Hz apart on two test QSOs — so the optimisation never did anything. It exists to stop a busy band pushing a reply past the immediate-reply window, which was the original complaint behind it.
- **The decode list is cleared when you leave simulation mode**, so phantom stations no longer linger in a list that is supposed to be real — and no longer sit there tappable.
- **The decode list and pileup are cleared when you switch between FT8 and FT4.** The two modes use different slot lengths, so rows decoded under the other timing describe a band the new mode cannot hear.
- **The practice simulator was silently broken with "Fast pounce" turned off** — which is the default. Phantom stations never replied at all, so every practice pounce timed out. A reply was scheduled one second later than the retry that reset it, and it lost that race every slot, forever. Nothing logged the miss; it simply looked as though the phantoms were ignoring you.
- **LoTW upload success detection** now matches TQSL's own test exactly (a substring check rather than an exact one), so a decorated-but-successful status can no longer be read as a failure.

### PSK Reporter is confirmed working

The one item v1.3.2 flagged as needing a field check has been answered. `QMX Panadapter v1.3.2` is listed under "Software in use" at [pskreporter.info](https://pskreporter.info/cgi-bin/pskstats.pl), with reports arriving from six stations — BD4AHS, KI0ER, VE3OFA, W5JSS, W5NR and W7STF. FT4 is reported as well as FT8.

Two things to know if yours looks dead: the first report goes out **five to five and a half minutes** after switching on, so a short test shows nothing; and PSK Reporter never acknowledges a report, so that page is the only place the truth shows. Third-party sites built on PSK Reporter data do not always display spots that were in fact accepted — which is exactly what led Samuel W7STF to think his reporting was broken while his spots were arriving normally.

#### Notes for testers

- **The QMX volume slider has not been tested against a radio.** No QMX was attached while it was written. The command format, the value read back from the radio, and whether the dB figure on the Tab5 matches the dB on the QMX LCD all want confirming. If the slider does nothing, or the useful range is squeezed into one end of its travel, that is the thing to report.
- **The tone picker has not been used on a crowded band.** It was verified against the practice simulator, which puts six stations at fixed frequencies — nothing like a real evening on 20 m. Reports on whether the occupancy strip matches what you can actually hear are welcome.
- **The busy-station hold has the same caveat**: the simulator cannot produce a real pileup.
- **The LoTW state/county path needs a US callsign certificate to exercise.** It is written so the fields are optional and never required, precisely because that could not be checked here.
- **Fast pounce (early decode)** from v1.3.0 remains on-air-unverified. ON/OFF decode counts on the same band and time are still the most useful report anyone can send.
- Live SD mirroring during a WiFi session is still a known limitation rather than a bug: the SD card and WiFi share a DMA controller. The start-up backup is unaffected.
- The one-off `tlsf_free` boot-time reboot first seen in v1.3.0 has still not recurred and is still being watched.

## v1.3.4 — 2026-07-29 — Finishing the QSO, and a TX frequency you control from the main screen

v1.3.3 went out in the morning and the reports came back the same day. This release is those reports: two real bugs in how QSOs finish, an invented signal report that should never have been in the log, a volume slider that worked but was unusable, and an occupancy map that was answering the wrong question. Plus the TX frequency control moved out of a corner and onto the main screen, with a live band picture beside it.

### A QSO is not over just because we said 73 (Roy KI0ER)

Roy worked VE3INB with auto-reply running. VE3INB sent his report, the Tab5 logged the QSO as complete and moved on to the next CQ — but VE3INB had never decoded the final `R73`, so he kept sending `KI0ER VE3INB R-10`, slot after slot, waiting for the one message that would let him close his own log. He never got it. Roy stepped in by hand and sent it himself, which produced a **second copy of the same QSO** in his ADIF log. He did it again. More copies. Meanwhile VE3INB gave up, and Roy is probably not in his log at all.

Two separate faults, and the second explains the first.

**The Tab5 now answers a partner who is still asking.** Nothing in the machine could act on VE3INB's repeated report. The record kept for resuming a broken QSO is deliberately erased on completion — that is what stops a fading partner being auto-resumed into a duplicate — and a completed QSO is otherwise finished, full stop. So the slot went to the next CQ while the previous contact was still unfinished on the other side.

If the station just worked comes back addressing us with a report instead of `RR73`, `73` or `RRR` — meaning they did not hear our final — the final goes out again, up to three times within four minutes. That check runs *before* anything can start a new contact, so the slot is spent finishing the previous QSO rather than beginning the next one. Nothing is logged a second time, and an armed CQ resumes by itself afterwards. This is what WSJT-X does, and it is what actually gets you into the other operator's log.

**And it will not log the same contact twice.** The log is written at exactly one moment, when the final leaves the air. Taking over by hand legitimately drives the machine through that moment again, which is where Roy's duplicates came from. The same callsign on the same band within ten minutes is now recognised as the same contact and logged once.

### Your log no longer contains signal reports nobody sent (Roy KI0ER)

Roy found `599` in the received-report column of his log and asked, reasonably, whether FT8 stations really were sending him 599.

They were not. That was ours. When a QSO finished without a numeric report ever being exchanged — the partner answers your grid and jumps straight to `RR73`, for instance — the ADIF `RST_SENT`/`RST_RCVD` field was filled in with `599`. In a CW or SSB log that is a harmless convention. In an FT8 log it is a **fabricated measurement**, and it was being uploaded to QRZ, eQSL and LoTW as though it had been measured.

Unknown reports are now left out of the record entirely. ADIF requires neither field and LoTW ignores both. The on-device log viewer shows a dash. Records already written keep their `599` — the log is not rewritten, since it may already have been uploaded.

### The occupancy map now answers the right question (Roy KI0ER)

Roy asked whether the new occupancy strip accounts for *which time window* you transmit in — because a slot occupied in the odd window may be completely free in the even one, and the answer decides whether it is a candidate for you.

It did not. It counted every decoded station regardless of the slot it was heard in, so a tone busy only in the *opposite* window showed as busy for you. On a crowded band that is most of the strip, and the automatic clear-slot picker was making the same mistake — steering away from slots that were in fact free.

Occupancy is now filtered by slot parity: two stations only collide if they transmit in the same window. One honest limit, because it is worth knowing rather than guessing: your own transmit window is only knowable once something is armed or running (a reply inherits the opposite of your partner's, and a CQ carries your `TXCQ EVEN`/`ODD` choice). With `TXCQ ANY` and nothing armed, there is no answer to give, so the map falls back to showing both windows combined — the same conservative view as before. When it does know, the free-slot line under the strip names the window it is showing.

### The QMX volume slider is usable now — and it works (Randy N4OPI)

Randy is the first person to have run the v1.3.3 volume slider against a real radio, and the news is good: the command format, the value read back from the rig, and the live dB on the LCD all work as intended. That was the release's largest untested claim.

His complaint was the travel. The slider covered the QMX's full protocol range of 0 to 199 dB, but everything usable sits inside the first ten percent of it — "anything beyond that is way too loud" — so every setting an operator actually wants was crammed into the leftmost couple of centimetres.

The slider now tops out at **40 dB**, double the highest useful value reported, so nothing reachable has been lost and there is five times the resolution where it matters. If you turn the radio past 40 dB with its own knob, the slider knob sits at the end of its travel but **the number still shows the radio's true dB** — the figure has to agree with the LCD, which is the whole point of the control.

Randy also noticed the QMX remembers volume per band. That is the radio's own behaviour, not the Tab5's.

### The TX frequency is a control on the main screen, with the band beside it

In v1.3.3 the transmit tone was a small chip that appeared next to "Active: N" only while a CQ or QSO was running — which is to say it was hidden at exactly the moment you were deciding where to transmit. It is now a permanent, full-height button in the FT8 left pane, always showing a number, defaulting to the conventional 1500 Hz.

- **A live occupancy strip sits under the slot countdown.** The same 50 Hz grid, the same occupancy data and the same colours as the picker's full-size strip, shrunk to the width of the left pane. Where the band is busy — and where you are in it — is now answerable at a glance without opening anything.
- **`TX Hold`, WSJT-X's "Hold Tx Freq".** A checkbox in the tone picker. With it on, the tone you chose is the tone used for every CQ and every reply, and a clash is reported but never acted on. With it off, the behaviour is as before: each transmission takes the nearest clear slot. A line under the checkbox states which of the two you are getting, in words. Both the tone and the hold setting survive a power cycle.
- **The parity preference is one button instead of two.** `TX: EVEN` and `TX: ODD` each toggled themselves off again, spending two cells of the pane on a three-way choice and leaving "any" as an implied state you reached by un-picking something. It is now a single button cycling `TXCQ ANY` → `TXCQ EVEN` → `TXCQ ODD`, keeping the colours the pair had.
- **`Active: N` is gone.** It was not useful information, and the status text below it — which wraps, and changes several times a slot — took over the line.
- **The tone is no longer repeated on the TX status line.** The button above shows it at all times and is also what moves it, so the copy was pure duplication, and it cost a line on the label that can least afford one.

In the picker itself: your own tone is now **white** and your partner's **pink** (against green and red occupancy bars, the old amber read as a warning and cyan as a third state, when both are really just "mine" and "theirs"), `Apply` is the same green as every other commit button in the app, the ±50 nudges and the clear/busy verdict are larger, and the layout is centred and better spaced.

### Bottom bar: WiFi signal strength as an icon

The `-NN dBm` figure is gone from the bottom bar. WiFi strength is now shown the way every phone and laptop shows it — a **fan icon** whose lit elements track the link: the dot alone above 25 %, plus the first bow above 50 %, plus the second above 80 %. All three stay faintly visible so the icon never changes width and the count reads against a whole.

That freed a useful amount of width, and it goes to the **SSID**, which is frequently long and was being truncated. The IP address is pinned to the right edge, the SSID sits beside it, and the icon follows the text. The centred UTC clock does not move: if an SSID is long enough to reach it, the SSID truncates rather than the clock shifting.

### Under the hood

**The settings dirty-bitmap was full, and is not any more.** Every one of its 64 bits had been allocated — the last went to the QMX volume slider in v1.3.3 — so the next setting that wanted to be remembered across a power cycle simply could not be. It is now a 128-bit set with 62 bits spare, and grows by changing one number. The `TX Hold` tone and flag are the first two settings to use the new room. There is no migration: nothing in flash depended on the old layout.

#### Notes for testers

- **The QSO-completion re-send is bench- and simulator-verified only.** Whether three re-sends inside four minutes is the right budget is a judgement about on-air conduct that only real contacts can settle. If a station needs more persistence than that, or if you see the Tab5 being *too* persistent, that is the report to send.
- **The parity-aware occupancy map has not been checked against a real crowded band.** The logic is right — stations in the other window cannot collide with you — but whether the strip now matches what you can actually hear is worth a look.
- **The QMX volume dB figure has still not been compared against a QMX LCD side by side.** Randy has confirmed the slider works and moves the volume; whether the two numbers read identically is the outstanding half.
- **Fast pounce (early decode)** from v1.3.0 remains on-air-unverified. ON/OFF decode counts on the same band at the same time of day are still the most useful measurement anyone can send.
- The **LoTW state/county** path still needs a US callsign certificate to exercise.
- Live SD mirroring during a WiFi session remains a known limitation rather than a bug: the card and WiFi share a DMA controller. The start-up backup is unaffected.
- The one-off `tlsf_free` boot-time reboot first seen in v1.3.0 has still not recurred and is still being watched.

## v1.3.5 — 2026-07-31 — Managing the log, pacing the CQ, and a way out of the wait

Another same-week feedback release. Don WB0LQW asked for three things — a way to clear the log from the Tab5, a way to work with the log without downloading it, and a CQ that stops calling after a few tries. All three are here. Roy KI0ER found that the v1.3.4 busy-station hold had no exit. And the settings drawer's touch handling got the fix that was promised on groups.io.

### Send CQ a few times, then pause (Don WB0LQW)

Don: "I usually send CQ 2-4 times and then pause... it would be nice if there was a counter, or a limit I could set."

Both now exist. Long-press **Call CQ** and the preset editor has a **CQ stop** button at the top right, cycling never / 1 / 2 / 3 / 4 / 5 / 10 calls — it applies the moment you tap it, no Save needed. While calling, the TX status shows the counter live: "call 2 of 4" (or just "call 2" with no limit set).

The stop itself is polite about timing: after the last unanswered call, the Tab5 listens through one more receive slot — an answer to your final call still starts the QSO normally — and only then stops and goes idle. The limit applies to every CQ run, including the automatic resume after a completed or timed-out contact, and each fresh sequence starts the count over. The setting survives a power cycle and travels in the config backup.

### The QSO log, in your browser (Dennis WN4FLA, Don WB0LQW)

Both Dennis and Don went looking for log management in the web interface and found only the download link — and Don had been told, wrongly, that a whole-log clear was already there. The clear function existed inside the firmware; no button had ever been wired to it. That is owned up to and fixed properly.

The QSO Logs menu now has **View / edit log**: the whole log as a table in the browser — call, mode, band, frequency, date, time, both reports, grid — newest first. **Click any column header to sort** by it, click again to reverse; sorting by date groups an activation's QSOs together, which was the practical need behind the "today-only download" request. Every row has a delete cross for removing that one record, and a **Delete all** button clears the whole log — that one asks you to type `DELETE`, because there is no undo.

Single-record deletion from the browser is deliberately paranoid: the delete request carries both the record's position and its callsign, and the Tab5 refuses if they no longer match — so a log that changed since the page loaded (a new QSO mid-view) can never cause the wrong record to be deleted.

### Delete all, on the Tab5 too (Don WB0LQW)

The on-device ADIF log viewer gets its own **Delete all** button, next to Close. Same two-tap confirm as the test-record delete: the first tap arms it and the label changes to "ALL 34?" with the live count, a second tap within five seconds deletes, waiting disarms it.

This is the POTA workflow Don described: clear the log at the start of the activation, and the ADIF file at the end is exactly what you submit — no editing, no filtering.

### A bug the missing button was hiding

Clearing the log never reset the QRZ, eQSL and LoTW upload positions. Since nothing could reach the clear function, nothing ever hit the bug — but the first operator to clear a 30-QSO log would have found their next 30 QSOs silently skipped by every upload, because the upload cursors still pointed past them. Fixed before it bit anyone: a cleared log now resets all three.

### You can now escape the busy-station hold (Roy KI0ER)

v1.3.3 taught the pounce to wait politely when its target is visibly working someone else, instead of keying up over their exchange. Roy found the flaw the same week it shipped: the wait had no exit. The hold deliberately disarms the transmitter, and the cancel action only existed while a transmission was armed or on the air — so the one state where you most want to opt out was the one state without a way to. You were committed to a station you were not actually working, locked out of pouncing on anyone else.

The status line now shows **TAP TO CANCEL** during the hold, in the same amber as an armed transmission, and tapping it drops the pounce so you are free to work anyone else. The abandoned exchange stays resumable for a few minutes in case the station frees up and you want back in. The same escape covers the CQ auto-stop's final listening slot.

### The settings drawer takes your finger seriously now (Don WB0LQW)

Drawer sliders and checkboxes responded intermittently — whether a slider moved came down to how still your finger was. Not a hit-target problem: LVGL hands the gesture to the scrollable drawer the moment a touch travels ten pixels, and ten pixels is nothing for a fingertip on this panel. A grabbed control now stays grabbed (the drawer no longer steals the gesture mid-drag), and the slider knobs' catch area more than doubled to 98 px after a bench test showed the first attempt was still too tight. The stated cost: a drag starting exactly on a knob or checkbox no longer scrolls the drawer.

One known leftover, deliberate: you still need to touch near the knob *horizontally* — a tap at the far end of the track does nothing. Making the whole track grab would let a stray tap jump the volume by 30 dB, so it stays knob-only.

### QMX volume: 50 dB, and the number is verified (Randy N4OPI)

Randy — still the only person who has measured this against a real radio — compared the Tab5's dB figure against the QMX's own LCD side by side: **they read identical**. Nothing in the volume path is unverified any more, closing v1.3.4's last outstanding claim about it.

The cap moved once more, from 40 to **50 dB**, on his third and best-informed report: his earlier "40 is not quite loud enough" turned out to have been measured with the antenna switched off, so what was missing was band noise, not gain range. With the antenna on, "40 seems plenty loud now. Maybe 50?" — so 50, with about 10 px of slider travel per dB. As before, turning the radio's own knob past the cap pins the slider knob at the end while the number keeps showing the radio's true dB.

#### Notes for testers

- **The CQ auto-stop's on-air pacing is bench-verified only.** The counter, the setting and the stop logic all work on the bench; that it stops after exactly the Nth unanswered call on a real band, and resumes cleanly on the next Call CQ, is Don's to confirm.
- **The busy-hold TAP TO CANCEL needs a live band to exercise** — the hold only engages when a pounce target is visibly working someone else.
- The **QSO-completion re-send budget** (three re-sends inside four minutes, v1.3.4) is still bench-verified only.
- **Fast pounce (early decode)** from v1.3.0 remains on-air-unverified.
- The **LoTW state/county** path still needs a US callsign certificate to exercise.
- Live SD mirroring during a WiFi session remains a known limitation rather than a bug: the card and WiFi share a DMA controller. The start-up backup is unaffected.

---

## v1.3.6 (2026-08-03) — the USB reconnect saga solved, a field crash fixed, and WiFi scan that works away from home

A pure fixes release — no new operating features, but two of the fixes close problems that have been part of living with the panadapter since the beginning. Everything below was found, reproduced and verified in a single marathon bench session with a serial monitor attached (Hoi An, with the QMX on firmware 1_04_004 by the end of the night).

**The "restart the QMX so many times" mystery — resolved into two separate bugs, both now handled.**

- **The Tab5-side wedge ("zombie device") — FIXED.** Powering the QMX off while it was streaming could fail the USB teardown inside the audio driver, leaving a dead device object permanently occupying the USB port: the QMX became invisible no matter how many times it was restarted, and only a Tab5 reboot recovered. Root-fixed in our USB-audio driver fork (the teardown now always completes), with a belt-and-suspenders automatic recovery on top: if a device sits unrecognized on the port, the Tab5 now electrically "replugs" the port by itself (verified live — twice — including once fired remotely through the wedged unit's own web server). Net effect: QMX off → on now reconnects in about a second, hands off.
- **The QMX-side wedge — detected and explained on screen; the fix belongs to QRP Labs.** After some Tab5 restarts, the QMX answers USB enumeration with a truncated device descriptor (8 of 16 requested bytes), forever — through bus resets, port power cycles, VBUS cuts and even physical cable replugs. Only restarting the QMX clears it. Reproduced identically on QMX firmware 1_03_002 and 1_04_004 and reported to QRP Labs. The Tab5 now recognizes the state and shows **"QMX USB is stuck - power-cycle the QMX to reconnect"** instead of sitting on a dead-looking screen.

**FT8 crash on radio power-on — FIXED (Dennis WN4FLA).** Turning the radio on while the Tab5 sat waiting in FT8 mode (or changing bands around that moment) could reboot the Tab5 — Dennis hit it three times in one morning. Reproduced on the bench with his exact steps on the first try, with the serial backtrace the field could never provide: the FT8 engine's periodic restart could overlap its own shutdown and tear shared queues out from under a live decoder task. The engine's internal communications are now owned per-instance, the shutdown waits are ordered correctly, and a new engine refuses to start until the old one is fully gone. Torture-tested with every radio-off/on and band-change combination we could invent: no crash.

**WiFi scan now works where it matters (hotel/POTA).** The WiFi setup's Scan button always returned "No networks found" whenever the stored network was unreachable — precisely the situation Scan exists for. Root cause: the automatic reconnect loop both starved the scan of radio airtime and (the killer) `esp_wifi_connect()` flushes the scan results before they could be read. Fixed with a scan-hold on the reconnect chain, harvest-before-reconnect ordering, a fix for scans started during the reconnect backoff, plus an automatic retry and proper UI timeouts. Verified five-for-five on hotel WiFi.

**Web UI: live TX status banner (Dennis WN4FLA).** In FT8/FT4 mode the web page now shows the same status as the Tab5's own TX label — red while transmitting (with the "call 2 of 4" CQ counter), amber armed/waiting, green QSO complete, orange timeout, and the persistent "CQ stopped after N calls - no answer" from the v1.3.5 auto-stop. The browser tab's title carries a red dot while transmitting, so even an unfocused tab signals from across the room.

**"Diag(saved)" download fixed.** With an SD card inserted and WiFi on, the saved-diagnostics download served an empty placeholder or a stale months-old card snapshot instead of the fresh crash log — hiding exactly the data it exists to deliver (found via Dennis's empty post-crash download). It now always serves the flash-persisted copy, including the rotated older half so rotation can't hide a crash lead-up.

**For builders:** two new standing patches this release — `tools/patches/apply_hub_recover_tolerant.ps1` (IDF patch #5: the hub driver's root-port recovery abort → tolerant, required for the USB auto-recovery to be crash-safe) joins the four existing apply-scripts, and the USB-audio fork (`components/espressif__usb_host_uac`, in-repo) carries its 4th patch (forced teardown on a dead device).

**Still on-air-unverified (carried over):** the v1.3.5 CQ auto-stop pacing and busy-hold cancel, the v1.3.4 final re-send budget, and v1.3.0 Fast pounce.

---

### Shipped in v1.4.0 — 2026-08-05

**Live spots on the spectrum, and three long-standing instability causes root-caused.**

**Live spots (POTA + RBN).** `main/net/spots.c` fetches `api.pota.app/spot/activator` (~95 spots, ~40 KB) about once a minute into a mutex-protected PSRAM store; `main/net/rbn.c` adds the Reverse Beacon Network telnet feed as a second producer into the SAME store, so the display never knows the source. Drawn by `main/ui/spots_lane.c` as a **see-through overlay on the spectrum** (FlexRadio convention): bright callsign centred on the spectrum's middle, a 2 px line dropping to the frequency axis, amber POTA / green RBN / **grey = already worked on this band**. Opacity fades with age and the spot disappears at 30 minutes. Band-scoped off-screen counters in the bottom corners, tappable, coloured like the spot they lead to. **Press-drag-lift** selection: press a callsign, drag to re-snap to the nearest, lift to tune — frequency **and** mode (CW / DiGi / USB above 10 MHz / LSB below; unknown mode leaves the radio alone). Bandwidth deliberately not forced — the QMX reloads its own per-mode filter on a mode change. Drawer section "Live spots (POTA)" + indented "Add RBN (CW skimmers)"; `spots_en` default ON, `rbn_en` default OFF (a continuous feed on this board's most delicate subsystem); both in the config export. RBN is band-filtered at ingest, deduplicated ~4.75:1, and holds a station for 10 minutes.

**ALL outbound HTTPS was dead — fixed.** Every TLS attempt failed at RNG seeding: `esp-aes: Failed to allocate memory for the array of DMA descriptors` → `mbedtls_ctr_drbg_seed returned -0x0001`, taking QRZ, eQSL, LoTW and the update check with it. On ESP32-P4 `SOC_AES_SUPPORT_DMA=1` and the IDF AES port has no small-buffer fallback, so even ctr_drbg's 16-byte operations allocate a descriptor array from `MALLOC_CAP_DMA|INTERNAL` — impossible with the pool at ~200 B. Diagnosed by measurement (a probe reproducing the exact allocation: succeeds pre-WiFi, fails after), not by adopting the standing theory. Fixed by moving AES/GCM/SHA to software; **MPI and ECC stay hardware**, so RSA/ECDSA — the expensive part of a handshake — is still accelerated. Also fixed: `update_check` was the only network path not pausing the spectrum WebSocket during its transfer.

**52 KB of internal RAM recovered — and it root-causes TODO #65.** Found with three commands never previously run: `idf.py size` (`.bss` = 201 KB, 45 % of DIRAM), `idf.py size-components` (**186,986 B of it in `libmain.a`** — everything outside `main/` was noise), `nm --size-sort -S` (named the arrays). Moved to PSRAM: `s_worked` (22.5 KB ADIF worked-call cache), two 11.25 KB FT8 heard-table snapshots (now one shared buffer), `s_rows` (8 KB row-widget pool). Deliberately left internal: `audio.c`'s `raw[]`/`decoded[]` and the `dsp.c` FFT buffers — hot paths, and v0.19.4 proved a PSRAM spill makes the STFT ~10× slower. Measured: `.bss` 201,108 → 148,056 B; boot internal free 166 → 217 KB; steady 22–24 → 78 KB; **low-water mark 0 → 32 KB**. `MALLOC_CAP_DMA` went from ~311 B to **40 KB with WiFi fully up**, which corrects the long-standing claim that WiFi consumed that pool — our own `.bss` occupied the DMA-capable region and WiFi was merely the last straw. That makes ONE root cause of the SD remount failures, the USB endpoint-alloc failures on a QMX reconnect, the crypto failure above, and reboots under load.

**QMX power-cycle lock-up fixed.** Switching the radio off delivered no `AE_DISCONNECTED` to the audio side (a documented quirk — the UAC handle just goes quiet), so `audio_task` kept polling a dead handle. On a *silent* device the read honours its 25 ms timeout; on an **invalid-state** device it fails instantly, so the loop spun flat out at priority 6 → **core 0 at 0 % idle**, LVGL starved, UI frozen, nothing able to recover. The spin was starving the very task that delivers the disconnect event. `audio_task` now yields 5 ms when a poll moved no audio (zero effect while streaming). Verified: `usbh_devs_open` errors thousands → 1, the disconnect event arrives 20 ms later, `USB: All devices freed`, worst `idle0` 0.0 % → 7.2 %, and the radio **re-enumerates immediately**.

**WiFi remembers several networks (Roy KI0ER).** Up to 6, most-recently-used first, built implicitly from successful connections — nothing to maintain. When the configured network will not come up, it scans after two failed connects and switches to the strongest remembered network on the air; rate-limited to one attempt per 30 s so it keeps looking without hammering the radio. The typed-in SSID stays the *configured* one, so coming home is unchanged. Picking a known network from **Scan** fills its password in. Exported as `[wifi_known]`. Hardware-verified end to end, including the roam, by dropping a phone hotspot.

**Roy KI0ER's FT8 findings — four of five real.**
- **Finishing a QSO properly.** The re-send budget ran out after 3 attempts in 240 s and we then resumed CQ over a partner still repeating his report. Now 6 re-sends over 300 s, **and** once spent the Tab5 stays SILENT rather than calling CQ — a new hold flag checked in `rearm_current()`, the single choke point for CQ arming, with a disarm so a queued burst cannot fire anyway.
- **Occupancy strip filling up permanently** (his "turns totally red, cured by restarting"). The parity-aware row-aging *pause* had no upper bound, and during a CQ run we are parity-locked essentially always — so every row on our own transmit window was kept for the whole session, and `build_tone_occupancy()` reads that list filtered to our parity, i.e. exactly those rows. Capped at 10 minutes.
- **What the strip is showing.** It now carries an **EVEN / ODD / BOTH** tag; the tone picker states which window it describes.
- **Alternating the hunt window.** Every candidate in one robot tick shares a parity (only stations heard in *this* slot are eligible), so the bias is between QSOs: an exchange takes a fixed number of slots, so finishing one returns you to idle on the same parity. After 3 pounces on one window the robot yields one slot.

**Also:** the **QRZ / eQSL / LoTW setup is no longer hidden** behind having logged a QSO (Brian WA6JFK tried three browsers looking for it); the `SPOTS_MAX` cap was silently truncating the live feed; and a spot-store race that could draw a callsign at another station's frequency is fixed.

**Verification worth recording:** two boot self-tests (`spots_lane_selftest`, `rbn_selftest`) check the overlay geometry, age curve and row packing, and the RBN parser against **verbatim captured feed lines** — plus device spot counts cross-checked against a PC query of the live POTA API (`off L40 R34 / 0 visible` matched 40/0/34 exactly). RBN's parser vectors are real wire data, not invented alongside the parser.

**Still on-air-unverified:** the new final-resend conduct, the parity alternation, and Roy's item 2 (decodes drying up after an hour with the strip going fully green) — that one is a different fault from the stale-state bug and wants a field retest against the recovered memory before anything speculative is changed.

### Shipped in v1.5.0 — 2026-08-06

**The manual answers questions now, instead of being a manual.**

**Context-sensitive help.** The built-in manual can be opened *at the right place* rather than at its contents page. `main/ui/help_topics.c` holds one table mapping a topic to a page and a heading, so exactly one file knows which chapter covers what; `reader_view_open_help()` scrolls to the heading (case-insensitive substring, so renumbering and small rewordings do not break it). The drawer's **User Manual** button now lands where you are — the panadapter chapter, the FT8 *receive* chapter, or the FT8 *transmit* chapter when a burst is armed or active, because someone mid-transmission is asking a different question. Warnings you cannot act on became warnings you can: the IQ-mode banner and the "turn on your QMX" prompt are tappable. **Deep links cannot rot silently** — `tools/pack_manual.py` parses the table and fails the build if a page or heading has gone (and `mkdocs_reader_export.py` now *raises* on a packer failure, which it previously swallowed as a warning; a failed pack leaves the previous `manual.bin` in place, so that would have shipped a stale manual invisibly).

**"Need guidance?" — a short list of symptoms, ranked from what the device can see.** New drawer button beside User Manual, and the QMX-off prompt offers **"Need help?"** (an off radio is often off on purpose, so it does not imply a fault). The panel lists what you *see* — "Nothing appears in the decode list", not "no CAT link" — because a novice cannot map their symptom onto our vocabulary. Rows the firmware can tell are happening *now* are highlighted and float to the top: no CAT link, IQ never confirmed, an empty decode list, WiFi down when it is supposed to be up. **The device ranks, the operator chooses — it never navigates on inference**, however confident. The list scrolls, and every row is scoped to the screen it was opened from (nothing about the spectrum is offered in FT8, where none is drawn). Two supporting accessors added rather than worked around: `ft8_screen_active_count()`, so the decode count needs no ~11 KB snapshot buffer on taskLVGL, and `panadapter_wifi_is_enabled()`, so WiFi switched off for POTA is not reported as a fault.

**The manual is read from the firmware, not from a copy of itself.** Intermittent "Could not cache the page" reports were root-caused by an honest diagnostic rather than a guess: one `else` branch had been claiming "page not in the embedded manual" for *two* different failures, and the log showed the truth — `short write to /spiffs/reader.md: 0 of 12031 bytes`. The page was found; the write failed. `/spiffs` is 1 MB shared with `qso.adi`, the LoTW certificate and key, and the diagnostic log's 256 KB rolling file plus a rotation, so on a used device there is nothing left. Since v1.3.2 the manual is compiled *into* the firmware, so the cache was writing flash in order to read it back — the round-trip is gone, and pages and the contents list come straight from the blob. No free space required and nothing left to fail. That also retired the earlier "page not found" mystery: the same fault, wearing the wrong label.

**Tofu boxes gone, verified against the manual's actual contents.** An inventory of `docs/mkdocs/**` found **43 distinct non-ASCII codepoints**; 37 now fold explicitly and 6 are decorative emoji dropped on purpose. Two causes, neither the one guessed at first: `add_label()` set its text **raw**, so the heading and blockquote paths reached LVGL unfolded — folding now happens at the single point where text becomes a label, so no caller can bypass it. And the Block Elements range was not in the table at all: **U+2591 appears 128 times**, so the waterfall and occupancy sketches were not drawing boxes, they were silently *vanishing* and leaving captioned blank space. Also added: box-drawing diagonals as `/` and `\`, geometric shapes as `^ v > < o *`, `1/2`, `~`, and spelled-out `tau`/`alpha`/`ohm`. A last box survived that sweep and was found by the operator: both markdown walkers copied **link and image label text byte-for-byte**, bypassing the fold they applied to everything else — so an arrow in prose rendered fine while the same arrow inside `[...]` drew a box. All four copy sites now go through one helper.

**A help overlay owns the screen.** One operator screenshot produced five complaints and four distinct faults, all the same mistake in different places — a widget that puts itself on top and never stands down. The FT8 drawer stacked on itself because its reflow started sections at a hardcoded `y`, above a comment warning it had to be kept in step by hand (the next person to add a button did not); it now reads where the sections actually begin. The Reader's own **Back/Exit/Contents** could not be tapped at all: the top-bar Band/Mode/BW hit zones are direct children of the screen, foregrounded above the overlay, and LVGL hit-tests children in reverse creation order without considering siblings — so the BW zone won every touch aimed at them. Panadapter navigation stayed live over the manual: the edge-swipe strips, their breathing grips *and* the separate drawer-grip button are now hidden while a help overlay is up, re-asserted every second so they can never get stuck hidden. And the QMX-wait prompt, which re-foregrounds itself as a keepalive, now stands down for the drawer and the panel too.

**No more transition animations, and the reason generalises.** Landscape runs at ~13 fps because every flush goes through the software 90° rotation, so the Reader's 220 ms slide was about **three frames** — not motion, just two or three discrete snapshots at intermediate offsets, which read as a flicker going in and as an unrelated page surfacing coming out. A cross-fade would be the same three frames at 33/66/100 % opacity, so animating differently was not the answer: one correct frame in, one out. **Back** is also hidden when there is nothing to go back to, with **Exit** sliding into its place — two buttons where one is dead just makes the operator guess which one leaves.

**Call CQ from the browser (Dennis WN4FLA).** A CQ run that has timed out or reached its call limit needed a walk back to the Tab5. The button sits under the web page's TX status banner, confirms first (it keys the radio, and a mis-click from another room should not put a carrier on the air), and shares one code path with the Tab5's own Call CQ button so the two cannot drift over the TX-hold tone, the EVEN/ODD parity or the active preset. Deferred to the LVGL task via a flag — the QSO state machine belongs to that task — and the flag is consumed even when FT8 is not up, so a stale request cannot fire minutes later.

**The station you are working stays at the top of the decode list (Don WB0LQW).** During an exchange the partner's replies sorted down-screen where they had to be hunted for: "there is no station that I am as interested in as the one I am trying to contact." Part of it already worked — anything containing your own callsign sorted first — but not the partner's CQ while you are mid-exchange, nor a message to a third station (exactly when you most want to see it), nor a manual reply before anything has come back addressed to you. A new top tier handles all three, matched on the row's **callsign** rather than its text so a third station merely mentioning your partner is not promoted, and covering both a live engine-driven exchange and a hand-typed reply. It releases the moment the QSO completes, because their closing 73 contains your callsign and the existing tier already holds it up there. **Deliberately ranked above messages addressed to you:** mid-exchange they are the same row anyway, and where a third station calls at the same time, the contact in progress is still what you are looking at.

**Smaller things.** Live-spot off-screen counters read **"< spots (3)"** rather than a bare "<3" — a number against the edge of the spectrum says neither what it counts nor that it can be tapped. The raw `PC`/`SW` strings are now logged, not just the scaled watts, after a field report of the FT8 TX power reading (BD4AHS — resolved on his unit by 1.4.0, cause unexplained; the divisor has been wrong in each direction before, and a report like that cannot be settled without the bytes the radio actually sent).

**Two documentation corrections worth their own line, because both had produced field reports.** The FT8 robot's worked-before skip is **not** enforced — it follows the operator's *Exclude worked before* checkbox like every other filter, and the notes claiming otherwise are exactly why a user expected duplicates to be skipped without ticking it. And the QMX USB descriptor wedge is **an empty data stage, not a short descriptor**: the logged "Unexpected (8) … expected 16" counts ESP-IDF's own 8-byte setup packet in both figures, so the radio returned **zero** descriptor bytes for `GET_DESCRIPTOR(DEVICE, wLength=8)`. The earlier "8 of 16 bytes" phrasing — including in the report sent to Hans — would have sent someone hunting a truncated descriptor that does not exist.

**Still on-air-unverified:** **Don's decode-list pinning** — the mechanism is confirmed present and provably inert with no contact in progress, but the pin actually firing needs a real QSO; a change-detected log line reports it engaging and releasing so the first operator to make a contact can confirm it from the diagnostic log without watching the screen. Also unverified on the air: the web **Call CQ** button's final key-down (the endpoint, the thread hand-off, the preset/tone/parity reuse and the error path are all hardware-confirmed; "the radio transmits when pressed" is inferred from sharing the button's code), and the wording of the guidance panel's rows against how operators actually describe these faults.

### Shipped in v1.6.0 — 2026-08-09

**The browser became a second operating position, and the manual stopped being made of characters.**

**Full web/Tab5 parity.** The web page could show you the band; it could not work it. It now can. The **decode list** arrives ordered by the device rather than re-sorted in the browser, so the two screens cannot disagree about who is at the top. **Replying to a station is the same tap** it is on the Tab5 — the same intelligent-Transmit path that decides which message comes next, with a confirmation step and the outcome reported back, because a mis-click from another room should not put a carrier on the air. Added with it: **live spots on the browser spectrum**, the **TX tone picker** over a live occupancy strip, **memory channels**, **settings you can type** (callsign, grid, the three CQ messages, the FT8 filters), the **pileup and grey-list views**, the **robot toggle carrying the same permanent unattended-TX warning** it has on the Tab5, **Antenna Tune** with its 60-second safety, the **time-source label**, and **help plus the entire manual served by the Tab5 itself** — no internet, and always the manual that matches the running firmware.

**`qmx.local`.** The WiFi layer picks its own network from up to six remembered, so the IP changes without anyone deciding it should — and the only place it was shown is the Tab5's own bottom bar, which is useless when the Tab5 is in the shack and you are not. An mDNS responder now answers to `qmx.local`. It cost internal RAM until the cause was measured rather than assumed: the component sizes its **static tables** for three interfaces and ten services, and we have exactly one of each — cutting those took the internal low-water mark from ~9 KB back to 22 KB. The PSRAM task settings tried first made **no measurable difference**; they are kept only because they match this project's standing rule for background tasks.

**Do not zero-beat the DX (Roy KI0ER).** Everyone answering a CW CQ zero-beat arrives as one mud-pit, and a QRP station 400–600 Hz off stands out. The QMX has no XIT — its own CAT manual says so — so this is **split**: receive on VFO A, transmit on VFO B held at A plus your offset. It is maintained in the CAT poll task rather than hooked onto our own tune path, which is what makes it follow **every** way the frequency can move: a tap on the panadapter, a spot click, a memory recall, a band change, the web page, and the radio's own tuning knob. CW and CW-R only; leaving CW clears it; it only ever clears split if the Tab5 set it, so an operator running their own split is left alone; and it re-asserts every 30 seconds so a radio that dropped split cannot quietly transmit on top of the DX. `FB`/`FR`/`FT`/`SP` are all in the 1.03 manual, so this needs no firmware gate. **Not verified on the air** — the CAT round-trip is confirmed on the bench, "does the DX hear me 500 Hz up" is not.

**RF gain, and a way to hand the radio back (Stan KC7XE, via Samuel W7STF).** RF gain is now a slider under the QMX volume, in dB, 0–99. Two things it does differently from the volume, both deliberate: it is a **per-band** value — the same figure the Band Configuration screen edits — so the Tab5 reads it from the radio instead of remembering a number that would belong to whichever band you were on last; and it writes on release rather than continuously, because unlike volume this is stored configuration. **Release radio** stops all CAT traffic so the QMX's own menu and its Terminal Applications have the port to themselves. That turned out to be more than a convenience: it also stands down the watchdogs, which read a deliberate menu visit as a fault and would eventually have cut USB power under the operator's hands.

**A radio that stopped sending audio now recovers itself (Roy KI0ER).** Decode lists went blank while transmit still worked, and only a QMX restart fixed it. Chasing it produced the mechanism, with Stan's analysis in a separate thread supplying the missing half: a trip through the QMX's front-panel menu can trip its own watchdog reset, the radio restarts, and **`Q9` IQ mode is session state**, so it is switched off — while the USB link survives the restart without the Tab5 seeing any disconnect. The result is a radio that answers every CAT command perfectly and sends no audio. The watchdog now escalates cheapest-first: at 30 s it simply **asks for IQ mode again** (free, invisible, and it fixes that case outright), at 60 s a soft audio reset, at 120 s the USB power-cycle you would otherwise perform by hand — capped so a genuinely dead radio cannot loop it.

**FT8 transmit-window fixes (Roy KI0ER).** Every occupancy strip — the mini strip on the FT8 pane, the full picker, and the web page's — now shows **both time windows, EVEN above ODD, always**. Your marker sits on your own window once a transmission has fixed it, and on both before that, because until then the tone is chosen but the window is not. The **"FREQ BUSY" warning never received the parity filter** the occupancy map got in v1.3.4, so it was counting stations in the window that cannot collide with you — which is exactly why it contradicted the green strip. The **auto-answer robot** now abandons a pick that turns out to be mid-QSO with somebody else and chooses another caller, rather than waiting through a contact it was never part of; a deliberate pounce still holds, because a willing pounce means you want that station. And a **listening slot** can be spent every N calls during a CQ run, so the picture of your own window stays current — off by default, since it changes on-air cadence.

**The manual's drawings are drawn now.** They were built from UTF-8 box characters, and the Reader folds UTF-8 to ASCII with **some folds changing the length of the line** — an arrow becomes `(right)`, one character into seven — so a line the author had aligned overran its box and wrapped. No font fixes that (a monospace font was tried and reverted the same day). Instead a fenced `qmxdiagram` block carries a **semantic** spec — what the parts are, never where they go — and it is rendered twice: by the Tab5 with its own widgets and colours, and to SVG at build time for the website, so the two surfaces cannot drift. All **12 drawings** converted, four diagram types, every spec validated by the packer at build time.

Redrawing them was an audit, and **seven statements turned out to be untrue**. The FT8 slot timeline claimed the receive window both ran to 14.999 s and closed at 4.5 s, and put the transmit opportunity at 4.0–4.5 s; the code cuts capture at **13.2 s** and puts the reply window in the **first 2.8 s** — the opposite end of the slot. The candidate cap is 140, not "~10". The CQ preset drawing still showed radio buttons for a dialog that has checkboxes. And the status bar has never had the **FPS readout** three separate documents claimed — the only frame rate in the tree is the WebSocket stream rate, which is why it appears on the web page and nowhere on the device.

**An A–Z index (context help, Layer 4).** 256 terms, one per heading, generated into the manual and sorted on the first real word — "6. Tap to Reply" files under T, where you would look for it. Deliberately data rather than a page of links: the Reader renders links as plain text, so an index written that way would have looked right and done nothing. Letters first, then that letter's terms, because 256 terms is 256 widgets and at ~13 fps building them all at once is a visible stall. The guidance panel's bottom button finally says **"Look it up (A–Z)"** — it read "Open the manual" precisely because this did not exist.

**The drawer is grouped.** Twenty-five sections had accumulated in build order, so the two QMX gain controls sat together but CW pitch was nine sections from the CW transmit offset. They are now **Station / Device / Radio / Network / Display / FT8 / Spectrum** under headings, with a **Basic/Expert** toggle beside the Settings title that says both where you are and what a tap gives you. Sections are positioned by a layout pass rather than rebuilt, and heights come from the sections themselves — the parallel table that had to be kept in step by hand had already fallen out of step twice.

**Web fixes found by using it.** Every manual page in a subdirectory returned **404 in the browser** — 15 of 19 — because the handler never URL-decoded its query and the browser sends `guide%2Fpanadapter.md`. Spots were not failing to stack, they were being **deleted**: all labels shared one row and any that would overlap was dropped along with its line, so a busy patch showed fewer spots than the counter claimed. The memory page could not reach its own bottom rows, and its instruction to "click a channel to tune to it" was never wired to anything but the buttons; channels can now be dragged to another slot or onto a bin. Save/Cancel/Close carry the Tab5's colour language instead of all being the same grey pill.

**Spots settle instead of jumping.** The store replaced its whole POTA slice every 60 seconds, so a station the API happened to omit from one response vanished and returned a minute later — and the order changed wholesale, which re-shuffled which spots got a label at all. It now merges: a fetch refreshes what it mentions and leaves the rest to age out. The Tab5 and the browser were also reading **different pools** — the browser scoped to the current band, the Tab5 taking every spot on every band — which is why their off-screen counts never agreed.

**Still unverified on the air:** the CW transmit offset (bench-verified over CAT, never keyed), the CQ listening slot's cadence, and the dead-stream watchdog's 30-second IQ re-assert against a real field occurrence.

---

### Shipped in v1.7.0 — 2026-08-09

**A Bluetooth mouse, phone spots, and knowing who can hear you.**

- **Bluetooth mouse.** A pointer that works *while the QMX is connected* — the
  case a USB mouse can never serve, because the radio owns the Tab5's only USB
  host and sharing it through a hub does not work on this hardware. Pair once;
  it reconnects by itself from then on, across reboots and firmware updates.
  Move, left click, and a scroll wheel that scrolls whatever is under the
  pointer. A Bluetooth symbol in the bottom bar shows off / scanning /
  connected, mirrored in the web UI. Off by default; enabling it needs a
  restart, because Bluetooth can only start once the link to the wireless
  co-processor is up. Costs about 5 KB of memory — the pools live in external
  RAM and the stack is sized for exactly one mouse, which is what keeps it
  affordable on this board.
- **DX cluster spots — the phone spots that were missing.** RBN is automated
  skimmers, and no machine can recognise a callsign spoken into a microphone,
  so every SSB station on the band was invisible. A cluster is people typing.
  Third source into the same lane, with mode worked out from the spotter's
  comment or your band plan, park/summit references picked out of the text, and
  relayed skimmer spots dropped so they cannot double what RBN already shows.
  Off by default.
- **Activation logging (POTA / SOTA).** Start an activation and every logged
  contact carries the reference automatically — with the contact count shown
  against the threshold, read from the log itself. Chases are tagged too, from
  spots the panadapter has already seen. The ADIF download can be limited to a
  single reference, so you upload that park's log rather than your whole file.
  Stopping is as prominent as starting, because the failure that actually
  happens is driving home with it still on.
- **SWR protection while transmitting.** The QMX reports SWR over the control
  link; above your limit (3.0:1 by default) the transmission is cut short and
  the transmitter latched off until you clear it. An FT8 burst is thirteen
  seconds of key-down, so a disconnected or wrong-band antenna has real time to
  do damage.
- **Propagation feedback — "who is hearing me".** Asks PSK Reporter which
  receivers have copied *your* call, listing distance, bearing and the report
  they gave you. The valuable case is the mismatch: stations you can hear that
  cannot hear you is a transmit-side fault, and from the receiving side alone it
  looks exactly like a dead band.
- **Spot lane de-duplication.** An activator spotted on POTA *and* heard by RBN
  was drawn twice, in two colours, at almost the same place; RBN also doubled
  itself where two skimmers rounded the same signal differently. One station is
  now one entry, and the RBN sighting is folded in as corroboration — a
  brighter marker meaning a receiver actually copied them just now, rather than
  a self-spot typed an hour ago.
- **Clock said GPS with no radio attached** (Don N2VGU). Once a QMX+ has been
  seen to be GPS-disciplined that is remembered, so an offline start keeps GPS
  timing without re-detecting it — but the clock label trusted that memory
  without checking the radio was still there, and kept claiming GPS while NTP
  was actually keeping the time. The Tab5 has no GPS of its own. The time was
  always correct; only the label was wrong.
- **Fixes.** A tune started from the web UI now says so on the Tab5 instead of
  transmitting silently. Antenna Tune no longer cancels itself after a second
  and leave the radio keyed — it was reading a mode value the QMX deliberately
  does not report while tuning. Manual corrections: the panadapter page
  documented an FPS readout and a colour-map label that have never existed.

### Shipped in v1.7.1 — 2026-08-10

**Tried a Bluetooth mouse on v1.7.0? Install this patch so your WiFi doesn't go flaky.**

- **The Bluetooth mouse was making WiFi unstable, and nothing said so.** Turning
  the mouse on could leave the web UI flapping between Connected and
  Disconnected, with the connection dropping and recovering for as long as it
  stayed on. The two look completely unrelated, which is why it took days to
  find: WiFi and Bluetooth share one link to the wireless co-processor, and the
  Tab5 was listening for *every* Bluetooth device in the building, continuously,
  forever. In a busy room that is thousands of advertisements a minute, and WiFi
  was left fighting for the same pipe. It now listens in short bursts, and once
  your mouse is paired the co-processor is told to ignore everything else — so
  the traffic never reaches the Tab5 at all. Measured on the bench: the
  underlying link errors went from about five a minute to **none**, with the
  mouse still connecting by itself and working normally. If you have not used a
  Bluetooth mouse, nothing changes for you.
- **The settings drawer would not close.** Swiping it away worked only if your
  finger happened to start on bare background — anywhere on a slider, a checkbox
  or a label and nothing happened, which felt random because it was. **Tap
  anywhere outside the drawer to close it.** (Michael KZ4LY)
- **CW transmit offset is settable by the hertz.** The slider covers 2000 Hz in
  10 Hz steps, which is about two pixels a step — fine for a rough setting,
  hopeless for an exact one. There are now **−50 / −10 / +10 / +50** buttons
  under it. The range is unchanged, deliberately: it runs to ±1 kHz because a
  station calling CQ wants to stand out, while someone breaking a pileup rarely
  moves more than 100 Hz. (Michael KZ4LY)
- **DX cluster spots stopped disappearing.** A cluster that simply had nobody
  typing was treated as a dead connection and dropped, roughly every 70 seconds
  — losing the spots it was holding each time. Quiet is normal on a cluster; it
  now stays connected.
- **The browser said GPS with no radio attached.** The same fault Don N2VGU
  reported in the clock, fixed on the Tab5 in v1.7.0 but missed in the web page.
- **A failed WiFi scan now says why.** "Scan failed — tap Scan to try again"
  used to leave nothing in the diagnostic log to explain it, and a scan that
  never came back would sit on "Scanning..." indefinitely.


### Shipped in v1.7.2 — 2026-08-10

**A Bluetooth mouse could stop reconnecting until you restarted the Tab5.**

- If a reconnection attempt failed part-way — which happens routinely, because
  the mouse powers itself down after about half a minute to save its battery —
  the Tab5 stopped trying. The pointer never came back, even with the mouse
  awake and right beside it, and only a restart fixed it. Verified over 14
  sleep/wake cycles: fourteen disconnects, fourteen reconnects, none missed.

Nothing else changed. If you do not use a Bluetooth mouse there is no reason to
install this.


### Shipped in v1.8.0 — 2026-08-11

- **SOTA spots.** Summit activations now appear on the spectrum alongside POTA, RBN
  and the DX cluster, fetched from [spothole.app](https://spothole.app) — Ian Renton
  M0TRT's aggregator, used with his permission. **Off by default**: it is a
  volunteer-run server, so nobody polls it who has not asked. Fetched once every two
  minutes, and when it is unreachable the spots already on screen simply stay until
  they age out — no banner, no error, nothing to dismiss.
  - Two silent bugs fell out of it, both older than this feature: a 12-character
    portable callsign (`HB0/HB9BXQ/P`) lost its last character, and a 10-character
    summit reference (`EA1/AT-125`) was logged as `EA1/AT-12` — a *different*
    summit. DX-cluster spots were affected too.
  - A chase is now logged with the right award programme: a summit worked via a
    cluster spot no longer goes into the log as POTA.
- **Fox/Hound (DXpedition) mode — hound side.** See the FT8 Transmit chapter. Off /
  Guided / Automatic. The Tab5 calls from above 1000 Hz, moves onto the Fox's own
  frequency when answered, and stops on its `RR73` without sending a `73`.
  Recognises a Fox by watching it work a queue rather than by frequency alone, and
  the transmit window says "as HOUND — will QSY onto NNN Hz" before you commit.
  **Validated in simulation only — no real DXpedition has seen it yet.** The Tab5
  cannot act as a Fox: that needs five simultaneous signals and the QMX is keyed one
  tone at a time.
- **Mouse and pointer.** A proper arrow instead of a dot, which turns **bright
  green** over anything a click would act on — a touch UI has no hover states, so
  what is live was previously invisible to a mouse user. The edge grips accept a
  click (a pointer cannot swipe), and the settings drawer and Memory Channels grew
  handles you can simply tap. The scroll wheel no longer jams when the pointer
  passes over a dropdown.
- **Spot mode filter.** "Mode filter the spots" hides spots you cannot work in the
  mode you are in — tapping a spot sets the mode as well as the frequency, so an
  unfiltered lane could drop a CW operator into FT8.
- **CW transmit offset narrowed to ±300 Hz**, and a stored wider value from v1.7.1
  is clamped on the next start. **The guidance was wrong too, and is corrected
  everywhere**: v1.6.0 and v1.7.x suggested 400–600 Hz, which is outside many
  operators' filters altogether. Around 100 Hz or less is what actually works — the
  aim is to land *inside* the other station's passband, most CW operators run 500 Hz
  or narrower (200 Hz is not unusual), and a QRP signal has least energy exactly
  where the filter is already attenuating (Michael KZ4LY). Roy KI0ER, who asked for
  the feature, uses +60 Hz.
- **Fixes.** The flash-persisted diagnostic log could stop writing silently and stay
  stopped (it now reports the failure and recovers by rotating); the "power-cycle the
  QMX" pop-up is gone, since it fired at a radio that was merely switched off and the
  screen already says so; the "Now turn on or reboot your QMX" prompt now stands down
  whenever any window is open instead of drawing across it.

- **RIT — receive off your transmit frequency, by tapping.** Asked for by Roy KI0ER,
  and shaped with Michael KZ4LY and Bill Carver: while you are running a frequency, a
  caller answering slightly off it can be pulled in without moving transmit. A **RIT**
  button at the top right of the spectrum arms it; a tap on the spectrum or waterfall
  then sets the receive offset onto whatever you tapped instead of retuning, and it
  stays armed so the next caller is another tap. A dashed magenta marker shows where
  you are listening, in the spectrum and down the waterfall, while the gold line goes
  on meaning the dial — and therefore transmit. The filter window moves onto the caller
  too. Retuning clears it, from every path. Available from the browser as well.
  - The QMX has real RIT in both 1_03 and 1_04, so unlike the CW transmit offset this
    needs no split trickery. ⚠ `RU`/`RD` are absolute *or* relative depending on a QMX
    menu setting the Tab5 cannot read, so every write clears to zero first and then
    moves once — which lands correctly under either setting.
  - Tap-to-RIT uses a 10 Hz grid whatever the mode. The normal tuning grid exists to
    land the *dial* on a tidy frequency; SSB's 250 Hz would have left five usable
    offsets inside the ±500 Hz limit.
  - ⚠ **The display sign is derived, not verified on a signal** — there is no antenna
    on the bench. If a steady carrier jumps when you engage RIT instead of standing
    still, say so and it is a one-character fix.

- **The browser caught up with the Tab5.** A control-by-control comparison, 87 commits
  after the last one. RIT and its marker; starting and stopping a POTA/SOTA activation,
  with a badge that appears while one is running so it cannot be forgotten; CW pitch,
  IF calibration, the battery charge limit, the 180° screen flip, Fox/Hound, simulation
  mode and the spot mode filter; and a "Prepare for flashing" item for an action that
  had existed since v1.6.0 with nothing to call it. The only thing still Tab5-only is
  the clock-sync window.

- **SWR protection could not be saved from the browser — check yours.** The field was
  shown, accepted your value, reported success, and the device discarded it. It has
  been that way on every v1.7.x build, so anyone who set it there and did not check the
  Tab5 has been transmitting without it. The browser now offers the same four
  thresholds the Tab5 does rather than asking for a number.

- **The browser's spectrum and waterfall now look like the Tab5's.** Samuel W7STF asked
  whether the black-level and contrast settings reached the browser. They did not, and
  chasing that found four separate faults:
  - the spectrum was quantised for transmission with its floor at **−130 dBm**, which is
    exactly where this receiver's own noise sits, so a quarter of the band arrived
    flattened against the bottom of the scale and the browser had nothing to measure a
    noise floor against. Widened to −150 dBm;
  - the browser was not applying the smoothing stage the Tab5 applies before drawing, so
    the **Spectrum smoothing** setting did nothing there;
  - it used its own colour ramp and its own floor arithmetic instead of the Tab5's;
  - and the Tab5 **re-seeds its noise floor about seventeen times a second**, so the
    per-bin adaptive floor has never actually run on any version. What the Tab5 draws is
    each bin measured against the average across the band, refreshed constantly — which
    is why it settles instantly and never lets a signal fade. The browser now does the
    same. **Consequence: the "Adaptive floor" setting does nothing and never has**, so it
    has been removed from the browser's settings page. The behaviour is deliberately left
    alone — the alternative is what it was designed for, where a steady carrier sinks out
    of sight over about a minute.

- **Spot labels stopped stealing clicks.** Samuel W7STF's "tuning oddity": clicking a
  signal in the browser put the VFO on a plausible nearby frequency where nothing could
  be heard. Clicking a callsign takes you to that station, which is intended — but the
  label's clickable area was as wide as the callsign and sat at the same height as the
  trace, so `OK/DL4ROB/P` owned **3.8 kHz** of band in which every click went to that
  station. The label no longer claims space above and below its text, so a click
  elsewhere in the same column tunes where you clicked, and hovering a label now shows a
  marker at the station's real frequency with its callsign, so nothing happens silently.
  Two more found in the same code: in CW every spot was drawn **700 Hz to the left** of
  its own signal, and the browser rounded clicks to a different grid than the Tab5
  (500 Hz in SSB where the Tab5 uses 250).

- **Bluetooth mice that are not the one on the bench.** The Tab5 assumed a single byte
  layout for movement — the 12-bit one a Logitech here sends. A mouse using 16-bit
  movement decoded to a vertical value about **sixteen times too large**, which drove the
  cursor into the top edge and held it there while horizontal still worked: exactly what
  Samuel W7STF reported. It now reads the descriptor every HID mouse publishes and
  decodes accordingly, with the old fixed layouts kept as a fallback. Tested against
  three real descriptors on the host; **not yet confirmed against his mouse**, and the
  log now records both the descriptor and what was made of it.

- **Two browsers no longer fight over the live view.** The Tab5 streams the spectrum to
  one browser at a time and the newest connection wins — but the displaced one used to
  retry after two seconds and take it back, so a second tab, a phone or a laptop left
  open made both flap between "reconnecting" forever. One session here logged **340**
  handovers. The displaced browser is now told, stops retrying, and says "another browser
  took the live view — click to take it back".

- **"Release radio" reworded** (Samuel W7STF: "not too helpful, in fact confusing"). It
  described what the software does to the radio; it now says what you are trying to do —
  **"Let me use the QMX menus"**, and **"Done - Tab5 takes over again"** while it is
  handed over. The pause and play icons are gone; a gear points at where you are headed.

### Shipped in v1.8.1 — 2026-08-12

A fixes release, almost all of it from field reports the day v1.8.0 landed.

- **The spectrum is tunable again wherever you can see it.** Most of the spectrum had
  stopped responding to tap-to-tune: only a window in the middle worked, so it felt like
  tuning only worked near the centre frequency, and the waterfall was fine. A change the
  week before had made the top-bar Band/Mode/BW/Zoom touch areas shallower so they would
  stop swallowing taps on the spot callsigns — but the tune code still assumed the old,
  deeper areas, leaving a band of the spectrum that belonged to nobody. Nothing opened and
  nothing tuned. The rule now is simply that **if the mouse pointer is white, clicking
  tunes**, and a finger behaves identically. Found with a mouse; a fingertip lands lower
  and rarely met it.

- **CW centre could not reach the value your radio uses** (Samuel W7STF, Roy KI0ER). It is
  the sidetone: with the QMX default, the filter centre moves the CW offset and sidetone
  with it. The radio offers **500 to 950 Hz in 25 Hz steps** — which of them you can pick
  depends on the CW filter width you have chosen — while the slider ran 600 to 800 in
  50 Hz steps. Wrong at both ends and on the wrong grid.
  - It also could not agree with the radio. The Tab5 pushed its stored value about four
    seconds into boot, and CAT does not exist until about seventeen, so that write never
    arrived on any boot. The Tab5 now **reads the centre from the radio** when the link
    comes up, which is what Roy asked for.

- **The CW transmit offset now clears up after itself** (Roy KI0ER). Switching it off did
  return the radio to simplex, so FT8 was never transmitting off frequency — but VFO B was
  abandoned at A plus the offset for the rest of the session, which is what the radio was
  showing. VFO B is now written back to match VFO A *before* the split is dropped (the QMX
  will not take it afterwards), and simplex is confirmed by reading it back.
  - **Still outstanding, and it is on the radio's side:** the QMX goes on displaying both
    VFOs even though it reports VFO A mode and simplex. Only a configuration reload or a
    power cycle clears it, and the reload also switches off the radio's IQ mode, which
    would cost you the spectrum — too high a price for a display. Reported to QRP Labs.
    Roy's workaround: switch band and back.

- **RF gain and volume disagreed between the Tab5 and the web page** (Samuel W7STF). Both
  read a cached value that only updated when the radio answered a query, so whichever
  screen you opened second showed the number from before your change.

- **Spot labels no longer claim kilohertz they do not own** (Samuel W7STF). In the browser
  each label was a click target across its whole width — a callsign can be 3 to 4 kHz wide
  on screen — with the spot's real frequency somewhere in the middle, so clicking a signal
  a couple of kHz from a spotted station took you to the station instead. A label is now a
  target only close to the frequency it marks.

- **The seconds can be set again** (Don WB0LQW, gesture by Roy KI0ER). Hours and minutes
  were editable and the seconds were not, so with no WiFi and no GPS there was no way to
  get the clock inside the second FT8 needs — which is exactly where Don was on a POTA
  activation. **Hold the SS box and release on the minute.** The clock is set on release,
  not when you tap Save, because the release is the measurement.

- **A "Show RIT button" setting** (Samuel W7STF), in the drawer under Radio and in the web
  settings, on by default. Turn it off if you never use RIT and would rather have the
  corner. If RIT is actually engaged the button appears anyway — a radio listening off
  frequency with nothing on screen saying so is not a tidy screen.

- **Saving settings from the web page could fail with "HTTP 400"**. The handler read the
  form into a fixed 1 KB buffer with a single read and no loop, so it worked only while the
  form stayed under that size. One more checkbox took it over and the whole save failed
  with nothing to say the body had been cut short.

- **The manual now states that a Bluetooth mouse must be BLE 4.0 or later.** The Tab5's
  Bluetooth comes from a co-processor with no Bluetooth Classic radio, so an older Classic
  mouse can never work and no firmware change can help — it never appears at all. Roy
  KI0ER's two Microsoft mice are that case; his MX Master is Low Energy and works.

- **Bluetooth mouse decoding is unchanged in this release.** The real fault was found — the
  Tab5 was reading only the first 22 bytes of the layout description every mouse publishes,
  so the description never made sense and it fell back to guessing — but the rewrite broke
  the mouse another way and was reverted. It will be redone properly. Samuel W7STF's
  symptom does not match the fault that was found, so there is likely a second one.

- **The QMX USB wedge (#74) was investigated properly and the diagnosis stands.** Six
  approaches were tried against a genuinely wedged radio, covering both recovery and
  prevention, including an orderly shutdown and holding USB power off through an entire
  reboot. All produced the identical failure: the radio acknowledges the setup packet and
  returns **zero** descriptor bytes. Nothing the Tab5 does changes it and only a QMX power
  cycle clears it. The sdkconfig records the negative results so nobody raises those
  timings again hoping.

## v1.8.2 — 2026-08-13

A field-report release. Everything here came from an operator's message this week.

### The radio's own spurs can now be removed from the display (new, off by default)

At some dial frequencies the QMX puts a comb of evenly spaced artifacts into the IQ
stream. They hold their position whatever you do, they do not move when you tune, and
they are still there with the antenna disconnected. Measured on the bench at 14.074 —
the FT8 calling frequency — the strongest sat **38.6 dB above the noise floor**, with a
second harmonic and a mirror image, and the noise floor itself was 5–6 dB worse there
than 6 kHz away.

A frequency sweep found the law behind them: a spur's baseband offset moves at
**16–50× the dial** (16.0 and 23.0 measured over several intervals). That is what makes
them findable without any calibration. Nudge the dial 25 Hz and a spur jumps 8–27 FFT
bins while a real signal moves half of one — a physical discriminator with an order of
magnitude of margin, not a statistical guess. Three measurements at *f*, *f*+25 and *f*
again identify bins that are strong and steady at *f* but collapse when the local
oscillator moves. Baseband DC is handled separately, because bin 0 cannot move when the
oscillator does.

**Settings → Waterfall → Spur suppression**, three positions:

- **Off** (default) — nothing is touched, and the marker code does not draw a pixel.
- **Subtract spur power** — removes the measured artifact in the power domain, so a real
  signal sharing a bin keeps its own contribution. Limited to about 12–17 dB: the spur's
  own level wobbles a few tenths of a dB, and a constant cannot cancel something that
  moves.
- **Erase spur bins** — interpolates the affected bins away. The comb disappears (+38.6
  dB → about +10 dB, below the waterfall's black level). A real signal sitting exactly on
  one is hidden while the dial sits still; nudging the dial slides the blind spot off it.

Results are cached per frequency, so returning to a frequency already learned needs no
nudge at all — which matters because FT8 sits on one frequency for hours. Detection takes
about 1.9 s and only fires 600 ms after the dial stops, so it never runs while tuning.
Suppressed bins are marked in teal on the line under the frequency labels, so what the
firmware is touching is always visible.

### A QMX without GPS no longer overwrites an accurate clock (Don WB0LQW)

Set the Tab5's RTC accurately at home, arrive at a POTA site, switch the radio on — and
the accurate UTC was replaced by the radio's power-on 00:00, after which FT8 stopped
decoding.

The clock was only ever protected from the radio while SNTP was fresh, and **offline SNTP
is never fresh**, so the protection could not help the one case that needed it. A QMX
without GPS is not a time reference: its RTC free-runs and restarts at 00:00 after any
power-off, while the Tab5's supercap RTC holds seconds-accurate UTC for 30–40 hours. The
radio is now refused whenever the Tab5 holds a clock it trusts, and the Tab5 sets the
radio instead — only when the radio is more than 3 seconds out. If the Tab5 has no good
time either, a QMX reading is still used, because something beats nothing.

### RIT can be parked and restored (Roy KI0ER)

**Long-press the RIT button** and the offset is remembered while RIT switches off;
long-press again and it comes back unchanged. Short press still clears it outright. The
button reads `RIT (+250)` in brackets while an offset is parked, so there is always
something on screen saying an offset is waiting — including when the button itself has
been switched off in settings. A parked offset is discarded when you retune, because it
belonged to the station that was off frequency.

This is for a round robin or a net where one station is off frequency: the offset comes
and goes as the turn passes, without re-dialling it each time.

### The RIT offset is shown on the waterfall (Samuel W7STF)

The offset now prints beside its own marker, as `+250 Hz`, so it can be read off the
spectrum rather than from the corner.

### The band strip stays visible out of band (Samuel W7STF)

It used to hide its contents entirely and leave an empty row, which reads as a fault. It
now fills with one flat block reading **"Out of band"** and returns to the CW/Digi/Phone
colours as soon as you are back inside a band. The marker and visible-span block stay
hidden while out, because there is no band plan to position them against. The strip
staying put also keeps the coarse-tune drag where the thumb expects it.

### The Operator Identity window no longer appears for unrelated faults (Don WB0LQW)

Calling CQ with a message that would not build popped the Operator Identity editor
whatever the actual cause, so an operator whose callsign and grid were perfectly fine was
sent to check them. The real error is now reported, and the identity editor is only
offered when the error is genuinely about identity.

Investigating that report also produced `test/ft8_cq_encode_harness.c`, which runs CQ
presets through the real encoder on a PC. It cleared the encoder of the underlying
report: `CQ POTA <call>` and `CQ QRP <call>` encode and round-trip correctly with and
without a grid. That fault is still open and needs a diagnostic log from the field.

### The panadapter no longer power-cycles a wedged radio for nothing

After certain Tab5 restarts the QMX answers every USB enumeration with an empty data
stage, and only a QMX power cycle clears it. The recovery that watches for a stuck USB
port was firing at this, cutting the port's 5 V for two seconds — which switches the
radio off in front of the operator and, as six falsified approaches on the bench already
showed, achieves nothing against this particular fault. It now recognises the radio-side
signature and leaves the radio alone, logging what is actually wrong. A genuinely stuck
port still gets its recovery, which is the case where it works.

### Documentation

- The offline/POTA section now covers switching the radio on, which is where Don lost his
  clock.
- A second frequency left on the QMX's own LCD after the CW transmit offset stands down
  is documented as a display artifact of the radio, confirmed by Stan KC7XE and known on
  the QRP Labs list. VFO B equals VFO A and split is off, both verified by read-back.
  `MU;` clears the display but silently drops I/Q mode, and the manual now says so.
- **"Adaptive floor" is documented as having no effect.** The per-bin floor it blends
  towards is re-seeded many times a second, so both ends of the slider produce the same
  picture. It was already absent from the browser's settings form for that reason; now
  the manual says it plainly rather than describing a control that does nothing.

## v1.8.3 — 2026-08-14

**A field-report release. Every fix in it was found by someone using the radio, and
most of them by one person.**

### QRZ and eQSL credentials can be re-entered (Brian WA6JFK)

The prompt for an API key or login only ever appeared when **nothing** was stored, so
a key typed wrongly — or one the service later reissued — could not be replaced from
the web page at all. The remaining routes were editing the config file by hand or a
full erase-and-reflash, which is what Brian asked whether he needed. He did not.

There are now visible **Change QRZ API key** and **Change eQSL login** rows under the
upload links, which appear once something is stored. LoTW already had Ctrl-click for
this, but a hidden gesture was not the answer either — Brian is the same operator who
could not find the QRZ setup at all in August, which is why that menu stopped hiding
itself.

**Works today on any build:** Files → Config download, edit the `qrz_key`, `eqsl_user`
and `eqsl_pass` lines, Files → Config upload. The new details are used by the very next
upload with no restart. That file holds your WiFi password in plain text too.

### The dB scale labels follow the range you set (Samuel W7STF)

They were hardcoded `-40 / -60 / -80 / -100 / -120`, which silently assumed the default
−130..−30 range. Set Min/Max to anything else — Samuel ran −118/−13 — and the labels
described a scale that was no longer there.

Now derived: the firmware picks the smallest round step that still fits in five labels,
so a **narrow range gets finer lines rather than fewer**. At the default range the
result is byte-for-byte the old five values, so this is invisible to anyone who never
touched the sliders.

The arithmetic lives in `util/db_gridlines.c`, deliberately portable so
`test/db_gridlines_harness.c` can link the real function rather than a copy. It earned
that immediately: the harness caught a wrong expectation, and a mutation run found that
no test reached the case where the `n > max_n` clamp is the only thing preventing a
write past the caller's five-element array.

### The Adaptive floor slider is gone (Samuel W7STF)

He asked why the waterfall has so many handles. The answer was that one of them did
nothing at all: the per-bin noise floor it blends towards is re-seeded many times a
second, so both ends of the slider produce the same picture. It had already been
removed from the browser for that reason. A control that cannot change anything is
worse than a missing one.

The stored value is kept, still exported with your configuration and still accepted by
the API, so the row returns the day the underlying floor tracking runs.

### The shaded passband is drawn where the radio actually filters (Samuel W7STF)

He measured a gap of about 250 Hz between the dial frequency and the start of the
shaded region. That edge was a fixed 200 Hz that never came from the radio.

Two errors, and the second is the one worth remembering. Digital modes do **not** use
the selectable SSB filters — the QMX operation manual names one fixed *"150-3200Hz wide
filter used for Digital modes"*. And in DiGi the radio reports `FW;` as **3200**, which
is the filter's **top edge, not a width**: 150 + 3200 would be 3350 and contradict the
manual. So the shading was drawn at 200–2900 where the radio is 150–3200.

Corrected and then measured on the screen: with a 37.5 Hz/px axis and the dial cursor
at x=641, the tint runs x=645–727, i.e. +150 Hz to about +3225 Hz.

The low corner for the **SSB** filters is not documented anywhere findable, so that one
is deliberately left at 200 and marked unverified rather than made tidy on an inference.

### RF gain no longer sticks on "reading…" (Samuel W7STF)

It asked the radio for the value and then painted the answer to the **previous** ask, so
on the first drawer open after boot there was nothing to paint — and nothing repainted
it when the reply landed. It cleared only on the *next* open, and a single unanswered
query left it stuck for the whole session. Since the gain is stored per band, it
returned on every band change.

It now fills itself in as soon as the radio replies, and says **"radio not connected"**
when the radio is not there, instead of a "reading…" that implied a conversation was in
progress.

*(The first version of this fix was falsified on hardware and rewritten: it counted its
10 s budget from drawer open, but CAT link-up is ~17 s after boot, so opening settings
early — the normal thing to do — expired the wait before the radio could possibly
answer. The budget now runs only while the CAT link is up.)*

### The dark bands at the edges of a zoomed view are about half as wide (Samuel W7STF)

Zooming filters the signal before re-analysing it, and that filter began rolling off
just inside the edge of what is drawn, so the outer part of a zoomed view was
attenuated — measured at −16.6 / −10.3 / −8.0 dB at ×2 / ×4 / ×8. Samuel's own estimate
of the affected width was accurate. It has behaved this way since zoom was added.

The filter is now twice as long (31 → 63 taps), which roughly halves the width of the
darkened band. Widening it instead was rejected deliberately: that trades a dark edge
for energy above Nyquist aliasing back in as **false signals**, which is worse. A dark
edge is honest.

Cost was measured rather than assumed, because this runs on the task that is the audio
ring's sole consumer: 1.95–2.02 ms per window at ×2 against a 21.3 ms window period,
1.10 ms at ×4, 0.64 ms at ×8. An A/B against zoom ×1 confirmed it lands on core 1
(84–90% idle → 56–85%), not on core 0.

### Out of band, the band strip is a coarse tuner (Samuel W7STF)

v1.8.2 made the strip stay visible out of band instead of leaving an empty row, and his
fair objection was that it then earned nothing — `Band: ---` in the top-left already
says as much.

Inside a band the strip is a **map**: where you touch is the frequency you get. Outside
one there is nothing to map, so it works the other way round. A handle sits in the
middle; drag it off centre and the dial moves, let go and it springs back. A full pull
to either edge moves by **half of what is on screen**, so two drags overlap instead of
skipping a gap, and it gets finer as you zoom in — his "contiguous as we scroll".

A plain tap out of band deliberately does nothing: with no band plan behind it, a tapped
position has no frequency to mean. In band, tap-to-position is unchanged.

### The browser's decode list shows distance and bearing (Tony Abbey)

**KM** and **BRG** columns after the audio tone, in the same order the Tab5 uses, with
the header reading **MI** when *Distance in miles* is ticked. The Tab5 works the
distance out and sends it, rather than the browser calculating its own, so the two
screens cannot disagree. Both fields are **omitted entirely** when either grid is
missing and the browser shows a dash — never a distance that cannot be stood behind.

### Also in this release

- New hidden dev action `{"action":"drawer","scroll_y":N}` so a drawer section below the
  fold can be screenshotted instead of its layout being taken on trust.

### Known and not explained

- **Core 0 sits at 0–5% idle in panadapter mode**, where this project's notes record
  ~14–35% historically. Not caused by the longer zoom filter — an A/B against zoom ×1,
  with the filter entirely off, showed the same figure. Not investigated.
- **The `FRAME-MISALIGN` counter added in v1.8.2 has still never fired**, across a full
  session with the radio streaming. That is not a refutation of the phantom-CW
  mirror-image hypothesis — the session ran with no antenna and with the Bluetooth mouse
  off, i.e. none of the load suspected as the trigger — but the cause remains
  **unconfirmed** and should not be described as found.

---

### Shipped in v1.8.2 — 2026-08-13

*(Backfilled 2026-08-16 — this entry and v1.8.3's were missed at the time.)*

- **Spur suppression** (`dsp/spur_map.c`, opt-in, default OFF). The QMX makes its own comb: +38.6 dB at 14.074 with the BNC open. A spur's baseband offset moves at **16–50× the dial**, so a 25 Hz nudge is a physical discriminator rather than a statistical guess. Two modes — subtract the measured power (~12–17 dB, can never hide a real signal) or interpolate the bins away. Cached per frequency, so a revisit needs no nudge. Teal marks under the frequency labels show what is being touched.
- **A GPS-less QMX no longer overwrites a trusted clock.** The old guard was "SNTP is fresh", and offline SNTP is never fresh — so it could not help the one case that needed it. Don WB0LQW arrived at a POTA site, switched the radio on, and its power-on 00:00 replaced his RTC.
- **RIT long-press parks and restores the offset** (Roy KI0ER); the offset is printed on the waterfall; the band strip reads "Out of band" instead of vanishing (Samuel W7STF).
- **The CQ failure path no longer blames the callsign** for an unbuildable message (Don WB0LQW) — and its new log line is what solved the underlying fault the next day.
- **`usb_replug` no longer power-cycles a wedged radio**, which the operator saw as his QMX being switched off.

### Shipped in v1.8.3 — 2026-08-14

*(Backfilled 2026-08-16.)*

A field-report release — every fix in it was reported by a user.

- **QRZ/eQSL credentials can be re-entered** (Brian WA6JFK): the prompt only fired when nothing was stored, so a mistyped key was unreachable.
- **dBm gridlines derived from the dB range** (`util/db_gridlines.c` + host harness). The mutation run found a real `max_n` overrun no test reached.
- **Adaptive-floor slider removed from the drawer** — it could not change anything, because the tracker it fed is re-seeded 17×/s.
- **Passband overlay corrected to the radio's real digital filter, 150–3200 Hz** — and `FW;` reports a *top edge*, not a width, in DiGi. Pixel-measured on `/ss.bmp`.
- **RF gain read-back repaints when the answer lands.** My first version counted its timeout from drawer open and was falsified on hardware, since CAT link-up is ~17 s after boot.
- **Zoom FIR 31 → 63 taps** for the dark zoomed edges; **out-of-band band strip became a centre-detented coarse tuner**; **browser decode list gained KM/BRG** (Tony Abbey), computed on the device so the two screens cannot disagree.

### Shipped in v1.8.4 — 2026-08-16

**The radio's own menus on the Tab5, and a batch of fixes that stop it doing things you did not ask for.**

**Radio menus (#147 — Randy N4OPI, seconded by Michael KZ4LY).** The QMX's own 80×24 terminal, on the Tab5 (Settings → Radio → Radio menus) and in the browser. For a QMX+ with no control panel this is the only way into the menu system at all.
- It runs on the radio's **second** USB serial port — interface 5, which is *not* contiguous with CAT's interface 0 because the audio function occupies 2–4. Measured: CAT frequency, mode and the S-meter keep running for the whole session. Enable it once on the radio: System config → GPS & Ser. ports → USB serial ports → 2.
- Closing walks the radio out through its own *Exit terminal* item, found by **reading the screen** rather than counting keypresses, so it works however deep you are. A two-minute idle watchdog and a browser-close handler are the backstops.
- The screen model (`util/ansi_term.c`) is host-tested against the **real bytes the radio sent**, re-fed at every one of 287 byte-split points. Reverse video is load-bearing: it is the only thing marking the selected item.
- Font is JetBrains Mono (OFL) at size 25 — a correctness constraint, not taste: the highlight is drawn at `col*CELL_W`, so only a size giving a whole-pixel advance works.

**Auto-answer safety (#142–#145 — Roy KI0ER), all four hardware-verified.** It waits until both transmit windows are mapped before its first call; cancelling a transmission also switches it off; a band change switches it off **by any route**; and it is off at every startup. The band case was genuinely broken — the stand-down existed only on the band-button path, so the web page, a spot, a memory recall and the radio's own knob all left it running into an untuned antenna.

**A TX offset chosen mid-QSO is honoured (#151 — Roy KI0ER).** The plumbing was always right; the *refusal* was the bug. A burst covers ~12.6 s of a 15 s slot and a QSO transmits every other slot, so roughly 40% of attempts were rejected outright, leaving the exchange on its starting offset. Now queued and applied the instant the burst ends.

**Spur suppression offers the mode that works first (#157 — Samuel W7STF).** Measured before changing anything: the detector finds 87 bins, strongest 38.5 dB over the floor, exactly as designed. But the menu offered the weaker treatment first — on the waterfall, Subtract is −28% and Erase −78%. Erase now comes first, leaves no dark notches, and its ~3 s learn is cached per frequency.

**USB mouse decoded from its report descriptor (#152 — Kevin KW6E).** A 16-bit X read as 8-bit made the horizontal axis wrap every 256 counts and the vertical axis nearly dead. Deliberately **no** speed setting was added: a scale factor cannot make one axis wrap while the other stands still, so it would have hidden the fault.

**A WiFi hiccup can no longer reboot the device (#131).** esp_hosted's transmit path gave up after two CMD53 timeouts 11 ms apart and restarted the whole P4 rather than drop one frame — a clean `esp_restart()`, so no panic dump and `reset_reason` reads `SW_CPU_RESET`. Now 8 attempts with a pause, then the frame is dropped and the link stays up; the restart survives only behind 32 *consecutive* failures.

**Smaller, all field-reported:**
- **ADIF viewer Close was red** — brighter red than "Delete all" (Gyula HA3HZ). Now neutral; in that panel red means only "this deletes your log".
- **A QSO that could not be written was reported as logged** — found while answering Gyula's question about log capacity. The write path checked neither `fprintf` nor `fclose`. It now refuses to count a contact it could not save and names the station on screen.
- **A top-bar label that lost the display lock stayed wrong forever** — the caller only fired on change, so one missed lock left the screen disagreeing with the radio indefinitely.
- **`ft8_status_set()` aborted the device if called before init** — `xSemaphoreTake(NULL)` is an immediate abort, and the FT8 screen could reach it while the QMX-wait prompt was up.

**Standing patch #6** — `tools/patches/apply_cdc_acm_close_tolerant.ps1`. `cdc_acm_host_close()` fed `usb_host_interface_release()` into `ESP_ERROR_CHECK` while allowing the client task only 10 ms to reap URBs, so a busy port turned a transient into a reboot. Retries the release, then logs and continues.

⚠ **Not verified in this release:** Kevin's mouse (no Surface Arc here — the new report-map log line will settle it), the ADIF Close colour on screen, the failed-write path (needs a full filesystem), and the SDIO drop path (needs a soak). **#118, the phantom CW mirror, remains open** — the IQ-mode explanation was falsified on hardware in Roy's exact configuration.

### Shipped in v1.8.5 — 2026-08-17

**Mostly the things people were already told were fixed, plus a batch more found the same evening — including a WiFi fault that turned out to be three patches quietly missing from the build.**

Six of these had been described as done in replies posted before v1.8.4 went out, which meant anyone who took those replies at face value went looking for them in a build that did not contain them. That is the main reason this release exists.

**Radio menus: you can now see what you are typing (#161, #162, #163 — Randy N4OPI, Michael KZ4LY).**
- **A block cursor is drawn.** It was tracked internally the whole time and simply never rendered, so editing a Messages field meant guessing where you were.
- **BS deletes leftward, and it took two goes to get right.** Randy N4OPI answered the open question from PuTTY — *"landing in a numerical field puts the cursor at the right most digit, Backspace deletes leftward and then you can type in the desired values, Del does nothing"* — and v1.8.5 first shipped that as 0x08, the byte a Backspace key "obviously" sends. It does nothing on the radio. **PuTTY's Backspace sends 0x7F by default**, so Randy's Backspace was 0x7F all along and his "Del" was PuTTY's Delete key sending an escape sequence. Every word he wrote was accurate; the translation into a byte was not. Measured on the radio with ▲▼ as a control to prove the key path worked: 0x08, ◀, ▶ and Enter do **nothing**, while 0x7F turns `11.5` into `11.` into `11`, and typing then appends. There is now one key, labelled **BS**, sending 0x7F.
- **An on-screen QWERTY**, on a keyboard button in the top row. It types straight into whatever field the radio has open — there is no local text box, because the radio's own menu owns the field and its cursor. Styled like every other keyboard in the app, and every button in the header row is now the same size, both after the operator used it and said so. *(Randy N4OPI, Michael KZ4LY)*
- **The fields that "would not increment" were never an increment problem.** Values longer than two digits, and values in tables, are backspace-and-retype; the arrows moving between columns in a table is the radio's own intended behaviour. So Randy's whole list — Max. PA voltage, the band config columns, CAT timeout, TCXO, the Virtual U3S values — is explained by one wrong byte rather than a missing feature.
- **Correcting a report by hand.** The web log viewer is called *View / edit log* and could not edit anything, only delete. The two report columns are now click-to-edit, and leaving one empty records that no report was exchanged. Deliberately narrow: only the reports can change, because callsign, band, mode, date and time are what QRZ, eQSL and LoTW match a contact on. An edit corrects the Tab5's log only — a copy a logbook already holds cannot be amended by re-uploading, and the page says so. *(Gyula HA3HZ)*
- **Reports are logged only if they were transmitted.** `RST_SENT` was recorded when a message was *armed*, and an armed message can be replaced before it reaches the air — which happens deliberately whenever the partner is re-heard with a fresher signal. So the log could carry a report that never went out, which is the same dishonesty as the fabricated `599` removed in v1.3.4. It is now latched from the burst that actually fired. *(Gyula HA3HZ)*
- **Leaving Radio menus hands the radio back properly.** Roy KI0ER found the waterfall misbehaving after a menu visit, cleared only by pausing and resuming by hand — which is the tell, because that path re-runs the IQ handshake and re-seeds the noise floor, and closing the terminal did neither. A QMX's IQ mode is session state that a trip through its own menus can drop.
- **The station you are working is never hidden by a display filter.** With *Show only CQ callers* on, an exchange with your own callsign vanished from the list — two filters were stacking, one hiding other people's CQs during a CQ run and one hiding everything that is not a CQ. The contact in progress is now exempt from all of them. *(Roy KI0ER)*
- **A pileup caller is answered from what they actually sent.** The automatic drain always sent a bare report, which is right for someone who sent a grid and wrong for someone who reported you. It now builds through the same code the manual **Transmit** button uses — the third and last instance of a bug family where the manual path was right and the automatic one lagged.
- **"Exit terminal" no longer re-opens the session.** This was mine: choosing Exit clears the screen, and a recovery meant for a lost opening character saw a blank screen and helpfully woke the radio back up. It is now bounded to the first 8 s after opening, where it belongs.
- **The menu path is on screen** when the radio has no second port — `System config → GPS & Ser. ports → USB serial ports → 2`, in both the Tab5 panel and the browser, rather than a toast that disappears. Michael's point was that the person needing that instruction is the one who never read the announcement.
- Also fixed while testing: the code that finds the highlighted row **skipped rows 0–1**, which is right for the main menu but wrong three boxes deep, where a submenu's own title sits on row 2 — so inside a submenu it returned the *title* instead of the selection. It now discriminates on the box border itself, which holds at any depth. It had never bitten because the exit walk sends Ctrl-Q three times before looking, i.e. it was correct by accident.

⚠ **Still not fixed, deliberately:** values over two digits, and values in a table, do not increment with ◀ ▶ — Max PA Voltage, the band-config columns, CAT timeout, TCXO, the U3S fields. Randy's own pattern is the lead. These need some key other than left/right, and the question has gone to QRP Labs rather than a guess going into a release.

**The clock no longer claims GPS it does not have (#173).** A QMX with no GPS at all was showing `UTC(GPS)`. The detector confirms GPS when the radio's second-tick agrees with SNTP inside 300 ms, and its reasoning said a clock the Tab5 had pushed could never pass, being "only whole-second accurate". It is not: the time is sent at whatever instant the call happens and the radio starts its second when it parses, so the phase we induce lands **anywhere in 0..1000 ms** — measured across successive pushes at **12 ms, 834 ms, 154 ms and 404 ms**. The same code confirmed GPS or not purely on the draw.

It was not just a wrong label. Once confirmed, the Tab5 **stops maintaining that radio's clock** — and a QMX's clock is not kept across a power cycle, so the one radio that needed the correction stopped getting it. The verdict also persisted, so an offline POTA session inherited it and began trusting a free-running RTC as authoritative. A clock the Tab5 has set is now never accepted as evidence about itself; the flag clears when the radio's clock is plainly its own again. Both branches were verified on hardware, including the exact case that used to lie: `agrees to 154ms, but WE set this radio's clock - not treating that as GPS`.

**The CW display follows the offset you actually set (#165 — Roy KI0ER).** The dial agreed with the radio but the waterfall did not, and tapping a CW signal tuned about 30 Hz off — so he transmitted off frequency as if XIT were on. The radio's CW offset was read in exactly **one** place, the one-time link-up sequence, and never again; the moment he changed it on the radio, the display's compensation froze at the link-up value for the rest of the session. A stale constant is what "not linear in the value I asked for" looks like, which is why his own formula had to be withdrawn. It is now re-read every 5 s while in CW, and nothing at all in any other mode. Verified by changing the radio under a running session and watching the value follow 700 → 650 → 800.

Measured first rather than assumed, because the approach depended on both: setting CW centre to 650 drags **both** CW offset and sidetone to 650 (so that is the right item to read, and it does track the centre), and repeated reads are stable with no `FW;`-style re-assert side effect — which is what makes polling it safe at all.

**A caller who answers your CQ with a report is followed (#167 — Gyula HA3HZ).** An operator who already knows they have you often skips the grid and reports you straight away. The correct answer is `R` plus your report, which acknowledges theirs and gives yours in one message; the automatic run sent another bare report instead and lost a cycle. The information was already there — the same function detected this case a few lines earlier to capture their report for the log, and the reply branch just did not use it. Tapping **Transmit** by hand always did the right thing, which makes this the second of three instances of the same manual-right/automatic-wrong split; the third was found by grepping for the class and is not bodged.

**Daily ADIF export with the date in the filename (#170 — Gyula HA3HZ).** A **Today only, dated file** link under the ADIF download gives that day's contacts as `qso-YYYY-MM-DD.adi`, so a daily file is self-identifying once saved instead of something to rename by hand.

**The red transmitting banner no longer covers the text under it (#166 — Gyula HA3HZ).** Measured in a browser rather than eyeballed, and worse than it looked: a 99-pixel panel holding 406 pixels of content with nothing to contain it. It can now shrink and scroll, and the status line no longer wraps to three lines.

⚠ **Not verified in this release:** the menu path on screen has not been *seen* — it needs a radio with the second port disabled; and Gyula's banner fix is verified by measurement in a browser, not against his screenshot. Roy's CW residual is also unsettled: a single stale value predicts an error of *requested − stale*, and his 30/40/140 would need three different stale values, so either he rebooted between tests or a second component remains — his own IF-calibration trim is the obvious candidate. He has been asked to retest rather than have three hand-read points fitted to a curve.

### Shipped in v1.8.6 — 2026-08-18

**A same-day fix release. v1.8.5 shipped with the browser interface completely dead, and that is the headline.**

**The web UI works again (#183 — Randy N4OPI, Michael KZ4LY).** One unterminated string literal in the page stopped the *entire* script running, so the browser drew its controls and then did nothing at all: no spectrum, no waterfall, no working buttons, "disconnected" in the corner, in both Chrome and Firefox. Anyone who used the browser had nothing.

It was not a typo. The literal was written by a script whose shell collapsed a `
` into a real newline before it was ever saved — the same collapsing that produced a NUL byte in one C file and a stray control byte in another on the same evening. The compiler caught both of those instantly; nothing caught this one, because the firmware build had no reason to parse HTML. **It does now**: the build extracts the page's script and refuses to compile if it does not parse, and that check was tested by re-breaking the literal exactly the way it shipped.

**A crash that was blamed on the radio (#182).** An overnight soak of v1.8.5 aborted at 1 h 57 m of a completely healthy FT8 session on `usb_dwc_hal.c`'s assertion that "an error should have halted the channel" — an assumption ESP32-P4 silicon does not honour. The reboot is the cheap part: an abort is a warm reset with the QMX attached, which is the one condition that leaves the radio unable to re-enumerate, so it then stayed dead for the remaining 5 h 26 m. The morning's report was "the QMX wedged during the night". The QMX was fine. This is now **standing patch #7**, and it reports the error instead of aborting — the recovery path was already written directly beneath the assertion.

**CW frequency display and tap-to-tune (#165 — Roy KI0ER).** A signal transmitted on 7.060.000 showed at 7.060.040, and tapping it tuned him 40 Hz off, so the far station heard him shifted. Two separate faults added up to that figure:

- The per-unit CW trim defaulted to **−60 Hz**. It arrived with the commit that first read the CW offset from the radio over CAT, so it was calibrated *before* that reading existed and never revisited. Worth a flat +60 Hz.
- The display offset was **rounded to a whole FFT bin**. A bin is 46.88 Hz, so that alone can misplace everything by up to 23 Hz — and by an amount that changes with the CW offset you choose, which is why the errors looked non-linear in the value set.

The trim now defaults to 0 (the slider stays, for real per-unit trimming) and the rounding remainder is compensated where it matters: a tap converts screen position to frequency correctly, and the dial marker is drawn on the signal rather than beside it. The arithmetic reproduces **both** of Roy's measurements — 650 Hz predicts +41, 700 Hz predicts +44, against his reported +40 — and both go to zero.

✅ **CONFIRMED ON A REAL SIGNAL** (Roy KI0ER, 2026-08-18, v1.8.6 + QMX 1.04.007): *"an incoming CW signal's peak on the waterfall aligns properly with the actual frequency now. If it is off a tad, it appears it's within 5 Hz."* Tested at his 650 Hz CW centre; other centre/offset/tone settings not re-tested. This shipped verified only by arithmetic matching his earlier numbers - the measurement has now caught up with it.

**Radio menus, all from Michael KZ4LY using it:**

- **You can see what you are typing past message 9.** The keyboard covers the lower half of the screen, so tall menus were edited blind. He suggested making the keyboard transparent; the screen now scrolls instead so the radio's cursor row stays above it — two layers of overlapping text are readable only if you already know what they say.
- **The no-second-port help says to power-cycle the radio.** He put the naive-user hat on deliberately and found the setting alone is not enough.
- **The two-finger blank actually works.** It was succeeding fewer than one try in ten, with the tune cursor stealing the gesture. Two fingers never leave the glass on the same instant, so a normal lift was measured as lasting until the *second* finger left — over the time limit nearly every time — and the finger left behind looked like a deliberate one-finger touch to both the pan handler and the tuning handler. ⚠ Not verified here; it needs two real fingers.

**Also documented (Stan Dye KC7XE):** in the band config table the Enable/Disable entries accept **E** and **D** as characters, and because those fields use the arrows to change the value, the arrows will not move you between columns while you are on one — step onto a numeric column first. That is the radio's own behaviour, and it explains something that otherwise reads as the arrows being broken in tables.

**Not a bug (Brian WA6JFK, answered by Roy KI0ER):** auto-answer is off after every restart by design. A radio that began transmitting the moment the Tab5 powered on might be feeding an antenna that is not tuned yet. WSJT-X requires arming transmit per startup for the same reason.

---

## v1.8.7 — 2026-08-19

**The browser panadapter stops freezing, your logs can go to your own Cloudlog, and the radio's menus show the radio's colours.**

### The web panadapter freezing for seconds at a time (Samuel W7STF, #177196)

His report was that it *"hangs from time to time, and then several seconds later it begins to animate again"*, and that it had been getting worse with every release.

Measured before anything was changed, because every "obvious cause" in this project's history has been wrong when measured. Over 9.6 hours on the bench the browser session was torn down **545 times**, roughly every 14 seconds in bursts, each costing a **median 2.2 seconds** of frozen display while the browser reconnected, worst case 4.5 seconds. Between the drops the stream ran at its full 10 frames per second. Feed traffic was heavily implicated — RBN 8.4x and the DX cluster 8.6x more likely in the two seconds before a teardown than at a random moment. Socket exhaustion was tested and ruled out.

But the feeds were the trigger, not the fault. **ESP-IDF's WebSocket send writes the frame with a single call and only treats a negative result as an error — and a partial write is not negative.** A frame that went out half finished was reported as sent. The browser then read the next frame's header as the tail of the previous one, saw a protocol violation, and closed the connection. That is why it froze for seconds rather than glitching one frame, and why it got worse as more background feeds were added: more congestion, more partial writes.

The July fix that stopped a stuck send freezing the whole web server made it more likely. That fix put a 400 ms timeout on the socket, and a send timeout with bytes already queued is exactly how a short write happens. **The freeze fix and this bug were the same line of code.**

Now the send loops until every byte is out, the frame header is built in front of the payload so the two cannot be split, and a frame that cannot be finished closes the session rather than leaving the browser reading rubbish. Congestion with nothing yet sent simply drops a frame, which costs nothing. The repairs are counted and reported, so the fix can be seen working rather than merely assumed.

**Verified on hardware:** 9.3 minutes under live feed load gave **0 teardowns** where the old build predicted about 9, **0 connection resets** where the old build logged over a thousand, and **8 partial writes caught and completed** — each one a stream that would previously have been corrupted.

### Upload to your own Cloudlog or Wavelog (Mark G4MEM)

The fourth logbook, and the only self-hosted one. Because the address is yours rather than compiled in, this is the first time the firmware sends credentials somewhere it does not already know.

Mark runs his on his home network with no certificate, and asked whether plain `http://` could be allowed when the server is on the same subnet the Tab5 is connected to. It can, and it is. That is not the same as an "ignore the certificate" switch, which was refused: the subnet test is a fact the firmware can check, and on your own network the packets never leave equipment you own.

Two deliberate limits. The check runs **on every upload, never cached at setup**, because the whole point is that you configure at home and then operate from a field site where the same name could be answered by anything. And plain HTTP needs a numeric address, since a name has to be looked up and what answers the lookup can differ from what answers the connection. Use `https://` for a hostname.

Records go in batches, Cloudlog does its own duplicate checking, and Wavelog works identically. If your server is on your own network this is the only upload that needs no internet at all, which suits POTA and SOTA better than the other three.

### The radio's menus in the radio's colours (Samuel W7STF)

Radio menus rendered everything white while PuTTY showed the same screens in red and green. The colour was being parsed and stored all along; both renderers simply discarded it. Fixed on the Tab5 and in the browser, from the same palette so the two cannot disagree. The selected-item highlight still wins wherever both apply, since losing it would cost you your place in the menus.

### Battery showing 100% then 0% with no battery fitted (Randy N4OPI)

On a Tab5 run from USB-C with no NP-F550, the readout alternated between 100% (8.4 V) and 0% (4.2 V). A no-battery detector already existed and was flapping in time with the rail rather than latching: it watched a five-sample window, so while the voltage sat at either value the window looked perfectly steady and the detector decided a pack was present again.

It now also checks two things a real pack cannot do — moving several volts between one-second readings, and running the device at 4.2 V. The web page is told as well, so it shows "USB" instead of inventing a percentage.

### Pick callers myself, while running CQ (Eric K3FNB)

> "When I am activating a park, I sometimes like to be a bit more engaged. If it is possible, could you have an option where I have to tap on a caller/hunter in order to initiate the exchange? I don't mind the firmware automating the rest of the exchange, I just would like to have the option to not auto-pounce on hunters."

New option in the FT8 Filter modal. With it on, a station answering your CQ does not start the exchange — they wait in the pile-up until you tap them, and the exchange then runs itself exactly as before. Only the *choice* becomes manual.

It deliberately keeps calling CQ rather than standing down. An activator wants the pile-up building while they pick, and a radio that went quiet would look like it had stopped. It also overrides "Auto-work pileup", because both settings decide who to work next and someone who asked to choose has not asked to have the strongest caller chosen for them a moment later.

Off unless you turn it on.

⚠ Verified in simulation mode, both ways — with the option on, a caller waits in the pile-up and no exchange starts; with it off, the same caller is answered automatically. Not yet used on the air, so if it misbehaves during a real activation please say so.

### A Bluetooth mouse whose pointer moved erratically (Kevin KW6E)

His Microsoft Surface Arc connected and scrolled perfectly but the pointer jumped about. Two things were wrong. The mouse fix that shipped in v1.8.4 went into the **USB** path, and his mouse is **Bluetooth** — so it never touched the code he was running.

The rest came out of the diagnostic log he attached, without needing his hardware. His mouse sends nine-byte reports with 16-bit movement; the firmware treated any report of five bytes or more as the layout of a Logitech M240, where the two axes share a nibble. His own report `00 06 00 0b 00 ff ff 00 00` is X=+6, Y=+11, and that arithmetic turned it into X=−1280, Y=0 — a large jump the wrong way with no vertical movement. Scrolling survived because the wheel byte lands in the same place either way.

The decode now picks between layouts that have each been captured off real hardware, and the same routine serves both the USB and Bluetooth paths — the USB one had the matching assumption waiting for the next mouse. The mouse's own report descriptor remains the preferred answer; this is only what happens when it cannot be read.

### A warning that blamed the wrong thing (Samuel W7STF)

After swapping cables he once got "is the radio set to 2 USB serial ports?" on a radio that was already set to two. The second port was opened exactly once, and any failure produced that message — so a radio still re-enumerating after a cable swap was reported as a configuration mistake. It now retries, and only names the setting when the radio is demonstrably present.

### Also in this release

- **A radio receiving on VFO B is put back on A**, and told you about it (Markus DL8MBY). Frequency writes go to VFO A only, so with the radio on B every tune went to a VFO he was not listening to while band select still worked — which is exactly why it looks like your own mistake rather than a fault.
- **Waking from the screensaver no longer acts on the tap that woke it** (Randy N4OPI). Sleep disabled the mouse pointer and left the touchscreen live.
- **The browser's spot and frequency labels are readable on a high-resolution display** (Randy N4OPI). They were being drawn at roughly half size.
- **A crash after about seven hours is fixed** — a bare `abort()` in ESP-IDF's USB driver on a state it treats as impossible. This is the fourth of that family. As with the last one the reboot was not the expensive part: it happens with the radio attached, so the QMX then could not reconnect for the rest of the night.
- **The flash-persisted diagnostic log no longer stops writing.** It reported "no space left" with 400 KB free — not a capacity problem but a garbage-collection one, caused by deleting a 256 KB file every 11 minutes. The boot log now lists every file with its size.
- **Two silent USB patches now count what they catch.** They cannot log, because they run in an interrupt, so a clean log could not distinguish "never happened" from "happened and was handled". Neither has fired yet, which is now a statement of fact rather than an inference from silence.
- **Entering FT8 could reboot the device.** All the decoder's monitors share one FFT scratch buffer, and the code that set that up freed each monitor's old buffer without checking whether it was already the shared one — so if the pool was ever built twice without being torn down in between, the same block was freed twice and the device rebooted. Caught on the bench while testing this release, and it is almost certainly the unexplained heap crash that had been on the list since v1.3.0. The reboot is fixed; the underlying double build is not, and now logs a loud warning instead of being survived in silence.

### Investigated, no change

**The first entry into Radio menus after a flash drawing blank** (Samuel W7STF) could not be reproduced: the first open after flashing plus six more were all clean. Randy N4OPI sees the same thing in PuTTY, which points at the radio's own redraw rather than at the Tab5.

---

*This is the archived "Shipped in" history. The live roadmap (Next up / Longer term) is in [`README.md`](../README.md).*


## v1.8.8 — 2026-08-20

Diagnostics + field reports.

- **#117 a crash now survives the reboot.** `util/panic_hook.c` wraps
  `esp_panic_handler` (`-Wl,--wrap=`) and stashes a record in RTC no-init RAM;
  the next boot logs it through the ordinary path, so it reaches `/api/log` AND
  `/api/log/saved` with reason, assert text, task name, uptime, registers and an
  `addr2line` line. Deliberately NOT a flash write from panic context — that can
  hang instead of rebooting. A valid record is also positive proof the reset was
  a real crash, which `reset_reason` never was here. Hardware-verified end to
  end: the wrap confirmed in the disassembly, and a deliberate crash decoded to
  the exact `abort()` line. Dev action `{"action":"panic_test"}` keeps it
  falsifiable (radio-OFF only — a panic reboot is the #74 trigger).
- **#199 the FT8 monitor pool could be built twice — root cause found.** The
  liveness flag was set inside the task, so it meant "has begun running" while
  both readers needed "exists"; these tasks are the lowest priority on the board,
  so the watchdog could look during the gap and spawn a second. Almost certainly
  the `tlsf_free` double-free open since v1.3.0. Fixed by claiming the slot
  before `xTaskCreate`; a sweep found a second instance (the decode task) and one
  false positive left alone.
- **record_decode dropped 0.18 % of decodes** (99 of 54,142, measured). Cause was
  CPU starvation, not lock contention — the holder went ~190 ms with no CPU,
  visible as an out-of-order log timestamp. Writer timeout 50 ms → 2 s; readers
  unchanged.
- **#214 BW label stuck on a CW filter after CW → LSB** (Samuel W7STF). The SSB
  pin is never cleared, so `FW;` stays suppressed on re-entry to SSB and nothing
  repainted the label. Repaint from the pin. Hardware-verified.
- **#216 out-of-band tuner on the web UI** (Samuel W7STF). Mirrors `ui.c`:
  centre-detented, full deflection = half the visible span, deflection measured
  from where the pointer landed, tap does nothing. Browser-verified.
- **#217 the takeover notice was a MALFORMED websocket frame.** RFC 6455 §5.2
  requires the minimal length encoding; the 1-byte notice used the 16-bit form,
  so browsers failed the connection instead of standing down and took the view
  straight back. Measured 16 takeovers/10 s → 2/25 s.
- **#215 made measurable, not guessed.** Colour was never missing (per-cell `fg`
  since day one, shipped on both screens in v1.8.7); the parser implements only
  0/7/27/30-37 and the Diagnostics screen sends more. Unhandled SGR codes are now
  reported via `/api/term` as `unk`. Harness mutation-tested. Needs one reading
  from a radio with two serial ports enabled.
- **Frequency label could stick.** A dropped `display_lock` write was permanent
  because the FA path is change-gated; the poll now re-asserts it.
- **#154 mutex-init audit** — `dsp.c` had six unguarded takes with `ui_init()` at
  main.c:202 and `dsp_init()` at 312; `ft8_greylist.c` had an unguarded site and
  a lazy-create race across two tasks. Three other files verified safe.
- **WS health counters** in `/api/status`.

## v1.8.9 — 2026-08-20

- **#146 the radio could be left transmitting, and now cannot.** Roy KI0ER's log
  is the whole mechanism: `cdc_acm: TX transfer timeout` mid-burst, then every
  write returning `0x10c`, so **both** `TA0;` and `RX;` were lost; the burst
  declared itself complete and the QMX transmitted until he power-cycled it,
  with the Tab5 UI normal throughout. ⚠ **The link recovered ~2 s later and
  nothing re-sent `RX;`** — which is why a burst-local retry (8 x 20 ms) is not
  sufficient on its own. `tx_cmd_critical()` retries the stop commands, and on
  failure `cat_request_force_rx()` hands it to the poll task, which re-sends
  `RX;` on every cycle whose send SUCCEEDS (the proof the pipe is alive) until
  it gets through. The poll task owns the pipe and is the first code to learn
  the link is back; ft8_tx has no business blocking a slot boundary for seconds.
- **#218 one-tap firmware update.** Three 4 MB app slots with `user_nvs` and
  `storage` at unchanged offsets and `factory` kept as a permanent known-good
  fallback; rollback enabled; refuses while transmitting or mid-QSO. Long-press
  to confirm ("release to confirm"), never automatic — an OTA reboot is a warm
  reset, i.e. the #74 trigger. Tab5 and browser share one vocabulary. Awareness
  was the bigger half: the update check had run since v1.1 with **zero callers**
  outside its own module, announcing itself only inside the Reader.
- **#117 crash records survive the reboot** (RTC no-init RAM, `-Wl,--wrap`), so
  a field crash is diagnosable from a diagnostic download for the first time.
- **#153 the SD diagnostic log continues while WiFi is on.** Previously a boot
  snapshot only — proven from Roy's own log, where `qmx-log.txt` never appears.
- **#220 flasher 44 MB -> 2.9 MB** (Gyula HA3HZ). The zip was built with a
  wildcard over a directory holding 27 historical flasher archives.
  `tools/make_flasher_zip.ps1` now packs an explicit list.
- **#219 mid-QSO tone relocation, nearest slot only.** Roy KI0ER established
  that decoders match on callsign not tone, so the old "never mid-exchange"
  justification was false; Gyula HA3HZ established the limit, that a narrowed
  receive window may not hear a big jump. Capped at 250 Hz and 3 moves.
- **#214 BW stuck on a CW filter after CW -> LSB** (Samuel W7STF): the SSB pin is
  never cleared, so `FW;` stays suppressed on re-entry and nothing repainted.
- **#216 out-of-band tuner in the browser**, mirroring ui.c exactly.
- **#217 browser stalls**: the takeover notice used the 16-bit length form for a
  1-byte payload, violating RFC 6455's minimal-encoding rule, so browsers failed
  the connection instead of standing down. 16 takeovers/10 s -> 2/25 s.
- **#222 spur suppression parked.** `dsp_get_zoom_spectrum()` bypasses
  `spur_map_apply()`, so it only ever worked at zoom x1. Code kept, drawer row
  removed. With an antenna the strongest tooth is 22.7 dB over the floor against
  38.6 dB with the BNC open.
- **#221 API audit**: 37 actions documented (14 were), and the error semantics
  corrected — `/api/cmd` answers an unknown action with **HTTP 200**, not 400.
- Frequency label re-asserted from the FA poll; `#154` mutex-init audit;
  `#199` FT8 monitor-pool double-build root-caused.

### Shipped in v1.9.0 — 2026-08-21

**The web page is fast again, the snap-on keyboard drives the whole app, and
updating from the device can finally be seen working.**

**Web UI performance — three separate faults, all measured rather than guessed.**

- **The page was served UNCOMPRESSED**: 263 KB with `Cache-Control: no-store`,
  so every visit re-downloaded all of it, on a link the 10 fps spectrum stream
  already shares. Now gzipped at build time to 83 KB (3.2x) with an **ETag =
  the running firmware's ELF hash**, so a reload of unchanged firmware is a 304.
  A cold load went **~95 s → 1.5 s**. The compression is a CMake step, not a
  committed artifact — `main/manual.bin` is the cautionary tale of a derived
  file shipping stale.
- **`esp_wifi_set_ps()` was never called**, so WiFi ran at IDF's default
  `WIFI_PS_MIN_MODEM`. Outbound traffic was unaffected (the spot feeds always
  worked), while inbound depended on the AP buffering for a sleeping radio.
  Measured over 494/252 samples: HTTP failures **14.4% → 0.4%**, TCP **15.2% →
  0.8%**, p90 latency **1137 ms → 543 ms**, with the router as a 0%-failure
  control throughout. Now `WIFI_PS_NONE`, set from the `STA_START` handler so
  all four `esp_wifi_start()` call sites are covered by one line.
- **⛔ The page was evicting the spectrum WebSocket.** `httpd` closes its
  least-recently-used session when the socket table fills, and
  `httpd_sess.c` refreshes `lru_counter` in exactly ONE place — when a request
  is **received** on that socket. `httpd_sess_update_lru_counter()` is a public
  helper the component never calls. Our WS only ever *sends* and deliberately
  never receives, so its position froze at the handshake and it was permanently
  bottom of the pile; the browser's own `/api/status` and `/api/decodes` polling
  was enough to get it purged. Measured session lifetimes **~10 s → ~28 s** from
  the one-line fix, plus the counter refreshed while paused and
  `max_open_sockets` 10 → 13.

⚠ **An adaptive WS frame rate was built and REMOVED the same day.** Its premise
was a "~12.7 KB/s link" measured while the page was still uncompressed and power
save still on; re-measured afterwards, six identical 86 KB fetches ran at min
9.9 / median 32.5 / max 74.7 KB/s. A **7.5x spread on identical work** means the
link is LOSSY, not narrow, and rate control cannot help that. Its own telemetry
confirmed it never engaged. The reasoning is kept as a comment in
`webserver_ws.c` — measure the spread before reaching for it again.

**The Tab5 snap-on keyboard (#233).**

- Enter/Esc wired into the five modals that had buttons and no keyboard: FT8 TX
  confirm, Antenna Tune (Esc only — it keys a carrier), the Reader, the guidance
  panel and onboarding. Esc also backs out of the memory page and the drawer,
  neither of which has a Cancel button.
- ⛔ **A latent bug found on the way**: `ui_kbd_set_buttons()` stored ONE pair,
  but these modals are built at boot and shown/hidden rather than created and
  destroyed — so the LAST MODAL BUILT owned Enter and Esc for the whole session,
  including while hidden. It is a registry now, and dispatch picks the entry
  whose button is actually visible.
- Arrows and PgUp/PgDn scroll the drawer and the manual, accelerating on
  repeated presses. **True long-press repeat is impossible**: String mode reports
  characters, never press/release, and holding a key produced two events 765 ms
  apart. Normal mode (reg 0x20, bit7) would give key-up at the cost of
  reimplementing the whole keymap — deliberately not taken.
- **Shortcuts, built on measured bytes.** The driver had been receiving a
  modifier byte with every keystroke and discarding it. Measured: **Ctrl = 0x01,
  Alt = 0x04**, key in the first byte, payload `[char, modifier]`; Sym and Aa are
  applied inside the keyboard's MCU. 25 actions, 9 bound by default, all Ctrl,
  with Alt left free. **Nothing that transmits can be bound** — a chord may open
  something, never key the radio.
- **User-defined shortcuts**: NVS-persisted, edited from the web page. A binding
  stores an ACTION ID, never a table position — appending an action is safe,
  renumbering one silently repoints somebody's saved shortcut.

**Update checking (#218).** 6 h → **30 min**, plus `update_check_now()` reachable
three ways: long-press the Tab5 version (which did nothing when up to date —
i.e. nearly always), tap it in the web page, or `/api/cmd
{"action":"update_check"}`. The check task sleeps in 500 ms slices so a forced
check does not wait out the interval. The **GitHub fallback is rate-limited to
hourly** and keeps its WS pause — measured at 48,764 B and 3.7 s against
latest.json's **139 B and 0.09 s**, which is why the small check no longer
pauses the stream at all.

**Field reports.**

- **Randy N4OPI ×5.** TX power/SWR hidden behind the exchange status — that
  whole strip rebuilt to lay out ACROSS rather than down, with the figures shown
  only while transmitting. TX tone picker off by 1–2 slots (the draw reserved
  34 px for the E/O letters, the click handler did not; error 0 at the left edge
  and 1.83 slots at the right). "Busy: working …" and "QSO cancelled" never
  clearing (a command outcome rendered as current state; now expires in 20 s).
  A worked station staying green (`get_pinned_call()` gated on `s_target[0]`,
  which deliberately survives completion for the final re-send; both accessors
  now share one predicate — verified through a real QSO, released 84 ms after
  the ADIF write). And **"Who is hearing me" silently truncating** at a 16 KB
  response buffer and a 64-report cap, neither logged — now 64 KB/128 with both
  limits reported, and **reproduced on the bench** hours later at exactly 128.
- **COUNTRY replaces GRID** in the web decode list, spelled out.
- **Don N2VGU**: the keyboard in Radio Menus, above.
- Confirmation dialogs removed from ordinary operating actions (Call CQ, mid-QSO
  Cancel, working a station, Antenna Tune). Destructive actions still ask.
- Mid-QSO buttons equalised; the bottom-bar version colour 0x808080 → 0xC0C0C0.

### Shipped in v1.9.1 — 2026-08-21

**A hotfix for the OTA download path announced in v1.9.0. It never worked
against a real download, on any version, ever, until this fix.**

Two bugs, both in the same `esp_http_client_config_t` block, both found on
hardware in the FIRST real attempt to download an actual release over OTA
since the feature shipped in v1.8.9.

- **The connection could never open.** `esp_http_client`'s response buffer
  defaults to 512 bytes; `github.com`'s own 302 redirect carries 5,159 bytes
  of headers (measured with `curl -I` against the real release URL, dominated
  by a large Content-Security-Policy header). Every download failed instantly
  with "could not reach the download (0xffffffff)" — the offer in v1.9.0
  worked correctly, the download it pointed at could not. Fixed with
  `buffer_size = 8192`. That alone was not enough: `http_client_prepare_first_line()`
  builds the outgoing request line into a SEPARATE buffer sized by
  `buffer_size_tx`, and after the redirect the request's own path+query for
  the second hop IS the entire signed CDN URL (~930 bytes, also measured) —
  overflowing a 512-byte tx buffer on the send side. Fixed with
  `buffer_size_tx = 8192`.
- **Once that was fixed, a genuine hardware watchdog reset appeared right at
  100%.** `esp_https_ota.c` sizes its own per-call image chunk as
  `MAX(http_config->buffer_size, DEFAULT_OTA_BUF_SIZE)`, so the same fix also
  made every download chunk 8192 bytes instead of a few hundred — ~400
  continuous read+decrypt+flash-write bursts back to back over a 3.2 MB
  image, with no yield point anywhere in the loop. Continuous, severe audio-ring
  overflow (tens of thousands of samples/s dropped, every second) ran for the
  entire download, escalating to `rst:0x7 (HP_SYS_HP_WDT_RESET)` — the same
  "interrupts/cache disabled too long" mechanism this board's documented
  cyan-flash bug already describes, sustained for minutes instead of one
  frame. Fixed with one `vTaskDelay(1)` per chunk.

**Verified on hardware, twice, against the real published release asset**: a
full download completed 0 → 100% in ~4m18s with zero crashes and zero audio
drops for the entire capture, printing the code's own success line. A second
run confirmed the fix survives a fresh boot.

⚠ **Consequence for already-deployed units**: this is client-side, so no
future release can OTA-update a unit that does not already have this fix — its
own currently-running code performs the (broken) download regardless of
target version. Every v1.8.9/v1.9.0 unit needs one cable flash to reach code
that can OTA at all; every update after that works normally.

⚠ Also recorded for the release process: `esp_https_ota_finish()` calls
`esp_ota_set_boot_partition()` unconditionally on success, so a bench OTA test
against a partially-fixed build silently repoints the next boot at the
just-downloaded (possibly older/unfixed) image via `otadata` — a plain reflash
of `factory` does not undo this. Recovery: `esptool erase_region <otadata
offset> <size>`, which returns it to blank and falls back to `factory`.

### Shipped in v1.9.2 — 2026-08-22

A field-report release: five things fixed or added, three of them from Randy
N4OPI.

**A stuck exchange that never logged (#234, Roy KI0ER, working K7FD).** His
diagnostic log showed `K7FD KI0ER R-17` retransmitted every slot for over ten
minutes while K7FD kept sending RRR, and the contact never logged. Root cause:
`ft8_qso_start()`'s only special-case for "this request already skips past
TX1" checked `kind == FT8_TX_KIND_REPLY` (a bare report reply). A
`FT8_TX_KIND_ROGER_RPT` request — built whenever the partner's own last
message to us was already a numeric report, so we reply with `R<report>`, not
a fresh grid — fell through to the unconditional default, `FT8_QSO_WAIT_RPT`.
That state expects THEIR FIRST report and has no "they already rogered us"
branch, only an explicit `got_rr73`/`got_73` skip-ahead, so every later decode
from that partner — including a bare RRR — was re-treated as a fresh report
and answered with another R-report, forever. `WAIT_RR73`'s handler already had
the correct bare-RRR handling (fixed for a different callsign, NH6L, back on
2026-07-27) and would have closed the exchange normally had the start state
been right. Fixed by adding a matching branch for `FT8_TX_KIND_ROGER_RPT` that
starts in `FT8_QSO_WAIT_RR73` instead — the single choke point all three ways
of starting this kind of exchange share (the auto-pileup drain, the pileup
modal, and a decode-row Transmit/Auto Pounce), so one fix covers all three.
Regression-tested in FT8 simulation mode: a full QSO through the exact
`WAIT_RPT`/`WAIT_RR73` transition this touches completed and logged normally.
Not yet reproduced against the specific 3-message sequence from Roy's report —
that needs a partner whose first message to us is already a report, which
sim's phantoms don't organically produce.

**The SWR-protection fault is visible from the web page now (Randy N4OPI).**
Before this the web UI had no visibility into a latched SWR trip at all — the
abort behind it read through as a bare "QSO Cancelled", and clearing it
required walking over to the Tab5 and tapping its prompt. `/api/status`'s
`ft8` block now reports `"swr_fault"` above every other TX/QSO state, same
wording as the Tab5's own left-pane label (`SWR X.X:1 - TX STOPPED - check
antenna - tap to clear`), and the banner is tappable in the browser exactly
like the Tab5 prompt — new `/api/cmd` action `clear_swr` calls the same
`ft8_tx_clear_swr_trip()` the Tab5 button does.

**"Who is hearing me" gets time windows and sortable columns.** The device
always answers with its fixed 24 h query, and every report carries its own
heard-at timestamp, so 15 min / 30 min / 6 h / 24 h chips and per-column
sorting are both pure client-side re-slices of that one fetch — no extra
device round trip per window or per column click. Summary figures (receiver
count, furthest distance) are recomputed per window rather than always
showing the full-24h totals. The FT8/FT4 decode list in the browser gets the
same sortable, clickable column headers, with a "↺ CQ callers on top" link
that appears once a column click has replaced the device's own
`ft8_screen_sort_rows` ordering, so nothing is lost getting back to it.

**Working an older pileup caller from the web page now actually works (Randy
N4OPI).** Clicking a "Calling you:" entry used to refuse outright —
`"%s is no longer in the decode list"` — the moment the caller's row had aged
out of the live decode table (`FT8_ROW_STALE_SEC`), even though the Tab5's own
pileup modal has always had a working fallback for exactly this case
(`ft8_pileup_modal.c`'s `row_work_cb`, added earlier for Roy KI0ER and Ken
KF0AYY field reports). `web_reply_drain()` (`ft8_screen_view.c`) now falls
back the same way: when the caller isn't in the live decode snapshot, look
them up in the pileup list instead and build a report-first reply from the
pileup entry's own cached SNR — the same shape `cqrun_answer()` and the Tab5's
pileup modal already use. Genuinely gone from both lists still refuses, which
is still correct (nothing to reply to).

Pileup entries now show their age too, on both screens: the web page's
"Calling you:" line gets `"Xs ago"`/`"Xm ago"` next to each caller (the
backend already sent `age` in `/api/decodes`' pileup array; only the frontend
was missing it — the Tab5's own pileup modal has shown this since it was
built). And the Tab5's main decode list's HRD (heard-count) column is now
**AGE**, in seconds since last heard — a more useful number for judging how
much to trust a row than how many times it's been seen, and matches what the
browser's decode list already showed.

Since that number now genuinely matters, **how long a row survives is
operator-tunable**: a new "Max age:" dropdown in the Filter modal (same row as
"Show only CQ callers"), 30/45/60/75/90 seconds, defaulting to 90 — the value
`FT8_ROW_STALE_SEC` has held since 2026-07-19. Stored as `ft8_filters_t`'s
appended `max_age_sec` byte; 0 (an NVS blob written before this field existed)
reads as "use the 90 s default," never as "expire instantly." The pileup list
is deliberately **not** covered by this setting — it has no expiry of its own
by design, which is the entire reason the report-first fallback above exists.

**Simulation mode no longer leaves real stations flickering on screen.**
Turning sim mode ON now clears the decode list and pileup immediately,
mirroring the existing clear on turning it OFF (previously only the OFF
transition did this). That alone wasn't enough with a real QMX still attached
and receiving: real decodes were never gated by `sim_mode_en` at all, so a
genuine station decoded moments after the entry-clear would silently
repopulate the list — reported as "some of the previous stations is
reappearing on and off... then finally disappear" (they were real, still
being decoded normally, and only stopped once they aged out or the band
moved on). Root cause confirmed by reading `decode_candidate_range()`
(`ft8_test.c`): its call to `ft8_screen_record_decode()` for a real decoded
candidate was unconditional, with no sim-mode check anywhere in the path —
unlike PSK Reporter spotting, which `net/pskreporter.c` already refuses while
sim mode is on, and unlike TX, which `ft8_tx.c`'s hard interlock already
blocks. Fixed by gating that one call on `sim_mode_en`, loaded once per
decode-candidate-range call (both decode-task cores) rather than per
candidate. Verified on hardware: with sim mode on and a real QMX attached and
streaming, all 7 phantom stations reached the decode list over multiple
cycles, each one paired with its own `ft8_sim: injected` log line, and zero
unlabeled (real) decodes appeared.

---

### Shipped in v1.9.3 — 2026-08-23

**The update flow stopped being a thing you had to learn.**

#### Updating, rewritten

Don N2VGU pointed out that "tap to update" described the wrong action at the
wrong moment: by the time it appeared the download was already on the device
and what remained was a restart. He was right about the cause rather than the
wording — the whole conversation lived in a ~264 px slot between the SD text
and the clock, so every state had to fit about twenty characters, and there was
no room to say what was actually happening.

- **The update now downloads quietly in the background** when one is available,
  so the only thing left for the operator is one decision. On by default, with
  **Settings → Network → Download updates automatically** to switch it off —
  each update is 3.3 MB, which is not free on the phone hotspot a POTA operator
  is using in a field. Downloading never applies anything; only a restart does,
  and only the operator can ask for that.
- **A window in the middle of the screen** (`ui/ota_modal.c`) carries the
  conversation in readable type with named buttons: *Restart now* / *Later*, or
  *Download now* / *Try again* / *Check now* depending on the state. It re-reads
  the live state every 500 ms, so a download that completes while it is open
  turns "Downloading" into "Restart now" by itself.
- **The bottom bar announces and no longer negotiates.** The line breathes
  gently while an update waits for a decision, and goes quiet once *Later* has
  been pressed — a pulse that never stops stops being a signal.
- **The 700 ms long-press is gone.** It existed only so that a stray brush from
  the 22 px band-plan strip directly above could not start a download or reboot
  a radio. Now that a press only opens a *dismissible window*, a stray brush
  costs nothing, so a plain tap is safe and the label saying "tap" is finally
  true. #237 dissolved rather than being reworded.
- **The band plan is much easier to hit.** It is 22 px with the bottom bar hard
  against it below and the waterfall hard above, all three doing different
  things with a tap. An invisible 50 px catcher above the strip gives it 72 px
  of touch while it still draws as 22; tap-to-tune gives up the same 50 px,
  which a 370 px waterfall can spare.

#### Internal memory headroom, which is what made background download possible

Background download is only safe if the device has room to do it while
everything else keeps running, and it did not. `ota_update_start()` needs 8 KB
of *contiguous internal* RAM for its task stack — it cannot use PSRAM, because
flash writes run with the cache off — and in FT8 with the radio streaming the
largest internal block measured **6,912 bytes**.

`size` → `size-components` → `nm --size-sort` named the two worst offenders in
four minutes: **`s_toc`** (9,472 B, the manual's contents list, touched only
while the Reader is open) and **`s_pub`** (4,608 B, a spur map for a feature
that defaults off), both sitting in internal `.bss` for no reason.
`EXT_RAM_BSS_ATTR` moved them, recovering **14,084 bytes**.

Measured in FT8 with the radio streaming ~48,000 pairs/s:

| | before | after |
|---|---|---|
| largest internal block | 6,912 | **19,456** |
| DMA pool free | 4,683 | **20,231** |
| minimum internal free | 2,519 | **10,067** |

The **OTA task's stack is now static and right-sized**: measured use is 3,216
bytes, so the 8,192 it asked the heap for was a round number rather than a
figure — and asking for it at the moment an operator presses "update" is asking
at the worst possible time. A static 6,144-byte `.bss` stack is 2 KB smaller
*and* cannot fail to allocate.

⚠ Engineering detail, including the falsified theories and the controlled A/B
that settled it, is in `CLAUDE.md` rather than here.

#### A real bug in every upload, not just updates

`fft_task`'s transfer-quiet branch read **one window (1,024 pairs) then slept
50 ms** — about 20,000 pairs/s against the ~48,000 the QMX produces. It fell
behind more than 2:1 and overflowed the audio ring for the whole of *every*
upload and every download, while its own comment claimed it prevented exactly
that. Measured as `DROPPED=17904 (ring full)` then `DROPPED=28128` a second
later. It now drains until the backlog is gone. This has been wrong since the
flag was written and affects QRZ, eQSL and LoTW uploads too.

Related: the download loop no longer stands the FFT down at all — the spectrum,
waterfall and FT8 decoding keep running throughout, with the quiet period
reduced to the ~1.9 s image verify at the end.

#### Also in this release

- **TXCQ ANY / EVEN / ODD on the web FT8 page** *(Randy N4OPI)* — the browser
  could start a CQ but not choose which 15-second window it went out in. It
  drives the same single piece of state as the Tab5's own button and re-renders
  from the device, so the two surfaces cannot drift apart.
- **SSB tune snap 250 → 500 Hz** *(Dave KX3DX)* — he asked for 1 kHz, noting
  that stations which stray sit at 0.5 kHz; 500 Hz was chosen because a 1 kHz
  grid cannot land on the very exception he named, and it halves the number of
  stops across a drag.
- The bottom-bar version line no longer collides with the SD text and the
  clock: `short_ver()` existed for exactly that and had never been applied to
  the *running* version, so a development build rendered its full
  `-N-gHASH-dirty` string in a shrunken font. Shortened in the composite update
  lines only — the idle bar still shows the full string, which is deliberate.

#### Known limitation

The arrow between the two versions is plain ASCII `->`. LVGL's symbol-font
arrow is a chevron that reads as `>` and is too heavy at 24 px; U+2192 is not
in this font and renders as a tofu box. A real arrow needs `montserrat_24`
regenerated with `lv_font_conv` — logged as #244.

### Shipped in v1.9.4 — 2026-08-25 20:46 UTC

A feedback-batch release: the FT8-specific settings get their own home on
both screens, the TX tone picker stops going stale while you decide, and the
web page finally works on a phone held upright.

**FT8 Options — one place for everything that's only meaningful in FT8
mode.** The Tab5's left-pane button was renamed **Filter → Options** (Roy
KI0ER): the modal it opens already held real behaviour toggles — Auto-work
pileup, grey-listing — not just filters, so the old name undersold it. The
web UI gets the equivalent concept properly for the first time
(`main/net/www/index.html`): CQ message presets and the FT8 filters group,
previously scattered through one long general Settings list behind the
bottom bar, now live behind a dedicated **Options** button next to **TX
tone**, rendered only in FT8 mode (`FT8_OPTS_GROUPS`, `setBuildForm(cfg,
ft8Opts)`). The entry button carries a **count** of currently-active
settings rather than a binary colour — a colour would always read "active"
for an operator who runs filters permanently, telling them nothing new each
time (Dirk DK7CVD's "a more granular approach" refined against Roy's
objection to a plain on/off indicator) — and hovering it lists which ones by
name (`ft8OptsSummarize`). Inside the panel, an active checkbox gets an
amber border/fill in addition to its own tick mark (Don N2VGU's
accessibility point: colour alone is unreadable to colour-blind users, so
the checkbox's own shape carries the signal too, the colour is redundant on
top of it, never the only channel).

**The TX tone picker no longer goes stale while you're deciding.**
`toneOpen()` fetched `/api/tone` exactly once, on open, with no refresh
until Apply or Cancel — so a slow decision (reading the E/O strip, weighing
which window to use) could cross a 15-second FT8 boundary for free, and a
station that landed on the slot you were about to pick stayed invisible the
whole time. `toneRefresh()` now re-polls every 3 s while the modal is open,
via `setInterval`/`clearInterval` on `toneOpen()`/`toneClose()`; the
operator's own in-progress pick (`toneSel`/`toneHold`) is never touched by a
refresh, only the busy/partner colouring redraws under it.

**The web page works on a phone held upright.** `html, body { overflow:
hidden }` combined with a `@media (max-width: 600px)` rule that outright set
`#top-right { display: none }` meant a narrow portrait screen didn't clip
overflowing controls, it deleted them from layout with no way back — landscape
never hit this because there was room for the same content at its natural
size (Randy N4OPI, iPhone Safari). Fixed in two parts: `#top`/`#bot` now
scroll horizontally (`overflow-x: auto`) instead of clipping, the same
pattern the decode-list table already used, and the narrow-width media query
no longer hides `#top-right` at all — swiping reaches it instead. A
`@media (orientation: portrait)` rule also allows the page itself to scroll
vertically as a fallback for the rare case the fixed-viewport grid still
doesn't fit.

**Battery display simplified, and now says when charging is capped on
purpose.** Cell voltage (`main/util/status.c`'s `%d.%dV`, and the matching
`.mv` render in `index.html`) is dropped from both the Tab5 and the web
page's battery readout — the percentage already carries the level, and
nobody reading the bar needs the raw voltage underneath it. In its place:
once the Battery Care charge limit trips (`s_charge_cutoff_active`), the
reading now appends `(limit)` on **both** screens — a new
`status_charge_limit_active()` accessor feeds `/api/status`'s `battery.limit`
field so the web page can show the same thing. Before this, "capped on
purpose at 80%" and "not charging for some other reason" read identically
(Don N2VGU).

**The snap-on keyboard can be attached — or reattached — any time, not just
at boot.** `tab5_keyboard_init()` used to probe once at startup and, on
failure, tear the I2C bus down entirely; a keyboard snapped on after boot
was never found for the rest of the session. Replaced with a single
persistent lifecycle task (`kb_task`) that keeps retrying every 2 s while
absent and detects a genuine detach (5 consecutive failed polls, ~250 ms —
long enough to ride out a transient bus glitch, short enough to notice a
real unplug quickly) by watching for the STM32 to stop acking, so unplug and
reattach mid-session both keep typing working without a Tab5 reboot —
verified live on hardware, caught mid-cycle in the serial log (`no longer
answering - treating as detached` at 27.1 s, `Tab5 keyboard detected` at
33.2 s). The keyboard's two RGB LEDs are forced dark (`REG_RGB_MODE` =
custom, both channels zero) on every claim, including a reattach — an
earlier attempt at this release tried a battery-status readout on the LEDs,
then a plain "active" green, and both were reverted: the LEDs run far
brighter than any status glyph needs, the Tab5 screen already shows battery
state, and stock "binding" mode turned out to be a richer state machine than
assumed (purple on a hot attach, green on a boot attach, contradicting the
simple attach/active pair this project's own notes originally described) —
so once the keyboard is claimed, there is nothing left for a light to
usefully distinguish, and it says nothing rather than something misleading.

**The macOS/Linux flasher script works on more systems.** `flash.command`
could ship with Windows line endings despite `.gitattributes` declaring
`eol=lf` for it — a working-tree copy had drifted to CRLF, which some
shells refuse outright (`bad interpreter: ...^M`) — caught and diagnosed by
a user on Fedora rather than by us (Michael K Johnson KZ4LY).
`tools/make_flasher_zip.ps1` now strips CR from every `.command` file
unconditionally at packaging time, regardless of what state the working
tree happens to be in on whatever machine builds the release.

#### Also in this release

- **Line-ending policy fixed repo-wide.** The same class of drift that hit
  `flash.command` turned out to affect 84+ other tracked `.c`/`.h`/`.html`
  files (LF-committed, CRLF on disk) with nothing in `.gitattributes`
  preventing it from recurring. Added `eol=lf` for `.c/.h/.html/.md/.py/
  .json/.yml`, matching the existing `.command`/`.sh` rule, and normalized
  every currently-drifted tracked file (`git add --renormalize .` found 59
  more beyond the initial extension-based sweep, mostly `test/wav_reference/
  *.txt` fixtures) — every file individually byte-verified as EOL-only
  before being included, zero functional change, rebuilt and binary-size-
  matched twice to confirm. Developer-only; no user-visible effect.

### Shipped in v1.9.5 — 2026-08-25 23:20 UTC

A fast-follow patch: two ADIF logging bugs, both able to cost real credit or
real data. No UI or feature changes.

**POTA/SOTA activation count double-counted duplicate contacts (Eric,
GitHub issue).** `adif_log_count_activation()` counted every logged record
toward POTA's 10-QSO (SOTA's 4-QSO) minimum, with no dedup by callsign - it's
the one function both the Tab5's Activation modal and the web UI's
activation pill read from, so both screens showed the inflated number.
Working the same station twice (Eric: KO4JON) made the device say "10
contacts, park activated" while POTA.app credited 9 unique stations and
rejected the activation - happened on three parks in one outing before he
worked around it by ignoring the on-device count entirely. Fixed by
deduping on callsign alone, not band/mode: the conservative direction, since
it can only ever show a number at or below what POTA would actually credit,
never claim activation early the way the old count could.

**Single-record delete could silently fail, or corrupt the log on a card
with damaged storage.** `adif_log_delete_record()`'s rewrite-to-temp-and-
rename never checked whether the write actually succeeded before deleting
the original file and renaming the (possibly incomplete) temp file over it
- unlike the QSO-append path in the same file, which already has this exact
`ferror`/`fflush`/`fsync`-checked pattern. Reported as "the delete UI runs
through its whole motion but the record is still there afterwards."
Root-caused on the dev bench down to the byte: `fopen("/spiffs/qso.tmp",
"w")` returning `ENOSPC` (errno 28), on a partition reporting 701 KB used of
934 KB while its actual files (`qso.adi` + `diag.0.log` + LoTW cert/key)
only added up to ~170 KB - the ~530 KB gap, plus a directory entry that
couldn't even be `stat()`'d, was orphaned/inconsistent SPIFFS index blocks,
not legitimate usage. `esp_spiffs_check()` (ESP-IDF's own consistency
check/repair) reported success but reclaimed nothing; `esp_spiffs_gc()`
then confirmed why (`SPIFFS_gc failed`, 0 bytes reclaimed) - that bench's
partition had a genuinely unrecoverable page, proved by a full format +
hardware self-test (write two records, delete one, verify the count: PASS).

Fixed two ways: `adif_log_delete_record()` now verifies the rewrite
actually succeeded before touching the original file, and surfaces a toast
instead of failing silently either way - so a real write failure is never
mistaken for "it worked." And since `esp_spiffs_check()` + `esp_spiffs_gc()`
together are far cheaper than asking an operator to reboot, both now run
once at mount (`adif_log_init()`), and the delete path retries once through
the same repair if it still hits `ENOSPC` live - so a real field unit whose
diag log has fragmented storage over a long uptime self-heals instead of
needing a power cycle, which is the case this bench's *un*recoverable page
was standing in for.

⚠ The dev bench's own corruption was NOT repairable in the end - it took a
full SPIFFS format (which wipes the partition: the ADIF log, the diag log,
and the LoTW certificate/private key) to recover the bench itself. That is
a one-time, hardware-specific recovery, not something this release does to
anyone's device automatically or ships as a user-facing action.

### Shipped in v1.9.6 — 2026-08-26

A POTA/SOTA logging release, all of it from a seven-page report Don Adams
WB0LQW wrote after four real park activations, comparing what the Tab5 writes
against what POTA, SOTA and the ADIF specification actually ask for.

**Your callsign is now `STATION_CALLSIGN`, the field POTA reads.** We wrote it
as `MY_CALL`, which POTA accepts and then warns about on every single upload:
*"No station_callsign field, assuming operator WB0LQW"*. It was guessing - it
happened to guess right, from his account, but a log should say who made the
contact rather than leave it to be inferred. `STATION_CALLSIGN` is the
spec-correct field and is what the log now writes. Records logged before this
release keep the old field name; POTA still accepts them, with the warning.

**Park-to-Park and Summit-to-Summit contacts can be entered afterwards.** The
web log editor (**QSO Logs -> View / edit log**) has a new **P2P ref** column.
This is the one piece of a park-to-park contact that no radio can tell you:
while you are operating, the other activator's park number is on the POTA spots
page on your phone, and nothing in the FT8 exchange carries it. So you note it
down, and when you get home you click that cell and type the reference -
`US-1241`, `G/LD-049`, `DLFF-0123`. The Tab5 works out the programme from the
reference's shape and writes both `SIG` and `SIG_INFO`, which is what POTA reads
to award the P2P; clearing the reference clears both again. A chase that was
logged from a spot already carried these fields automatically - this is for the
contacts made without one.

A reference must contain a dash to be accepted. `US1241` is refused rather than
written, because that value goes out as a claim that a specific park was worked,
and a missing reference is honest where a wrong one is not.

**FT4 contacts are logged the way the ADIF specification defines them:**
`MODE=MFSK` with `SUBMODE=FT4`, instead of `MODE=FT4`. ADIF makes FT8 a mode in
its own right but FT4 only a submode of MFSK - an asymmetry, but the standard
is the standard, and it is what WSJT-X writes and what other software expects to
read. POTA accepted our old form, but ADIFMaster - the free editor Don uses to
prepare a log before submitting it - refuses to open a file that declares FT4 as
a mode at all. FT8 records are unchanged.

LoTW uploads are unaffected: LoTW keeps its own list of modes and has no MFSK in
it, so the pair is turned back into `FT4` before a QSO is signed, and the file
that goes to LoTW is byte-for-byte what it was before. eQSL and QRZ both prefer
the new form. As with the callsign field, FT4 QSOs logged before this release
keep `MODE=FT4`; a **Today** download after upgrading gives you a file in the
new form.

**Also fixed:** editing a record verifies the rewrite before replacing the log,
the same protection single-record delete got in v1.9.5 - on a filesystem that
has filled up, an edit now fails cleanly and says so instead of risking the log
it was rewriting.

Two of Don's suggestions were deliberately not implemented. Dropping
`FREQ`/`RST_SENT`/`RST_RCVD`/`GRIDSQUARE`/`MY_GRIDSQUARE` would tidy the file
for POTA, which ignores them, at the cost of QRZ, eQSL, LoTW and your own record,
which do not. And SOTA's own `MY_SOTA_REF`/`SOTA_REF` fields are still not
written - `SIG`/`SIG_INFO` is valid ADIF for a summit too, but whether SOTA's
uploader reads it needs a SOTA activator to confirm before anything is changed.

Alongside the ADIF work, this release carries the first reports off v1.9.4 and
v1.9.5.

**The bottom-bar menus work again on an iPhone.** Tapping *QSO Logs* highlighted
the button and did nothing at all *(Travis AK6TB)*, or opened the menu behind the
decode list so a selection could be made but not read *(Randy N4OPI)*. Both come
from one line added in v1.9.4 to make the bars scroll sideways in portrait: it
also makes Safari treat the bar as the frame those popups are positioned inside,
which either clips them away or drops them behind the page. That line is gone,
and the menus have been moved out of the bar entirely so no future change to the
bars can reach them.

**"Check for updates" no longer says you are up to date when you are not.** A
check asks GitHub and takes a few seconds; both the Tab5's update window and the
browser's version label were repainting the *previous* answer immediately after
the press, so you were told "Up to date, you are running v1.9.3" about a release
that already existed — then the offer appeared on its own a moment later, by
which point it read as the button having failed *(Michael KZ4LY, Samuel W7STF)*.
Both now say **checking** until the answer actually arrives.

**The mouse wheel tunes the radio.** Over the spectrum or the waterfall, one
click is **10 Hz in CW and the digital modes** — fine enough to zero-beat a CW
signal by ear — and **100 Hz in SSB** *(Roy KI0ER, seconded by John Dusek)*. It
stops at the band edges, a fast spin is not lost, and anything covering the
panadapter takes the wheel instead, so the dial never moves under a window you
are reading.

**The wheel also stops scrolling panels into blank space.** Winding past the last
row of the settings list or the QSO log used to carry the contents off the screen
entirely, leaving the panel empty until you wound it back *(Roy KI0ER)*. It now
stops at the ends, and hands the click to whatever is behind when there is
nothing left to move.

**You come back from the radio's own menus where you left.** Using **Radio
menus** to check something — Hardware Tests → Diagnostics, say — could leave the
radio on 160 m whatever band you started on *(Randy N4OPI)*. Closing the session
now puts the frequency and mode back if they moved, alongside the I/Q-mode
re-enable that was already there. If you changed band deliberately while you were
in there, that gets put back as well: the Tab5 cannot tell the two apart.

The rest of this release came from the first days of v1.9.4 and v1.9.5 in the
field.

**The mouse wheel tunes the radio.** Over the spectrum or the waterfall, one
click is **10 Hz in CW and the digital modes** - fine enough to zero-beat a CW
signal by ear - and **100 Hz in SSB** *(Roy KI0ER, seconded by John Dusek)*. It
stops at the band edges, a fast spin is not lost, and anything covering the
panadapter takes the wheel instead, so the dial never moves under a window you
are reading.

**The wheel also stops scrolling panels into blank space.** Winding past the last
row of the settings list or the QSO log used to carry the contents off the screen
entirely, leaving the panel empty until you wound it back *(Roy KI0ER)*.

**The bottom-bar menus work on an iPhone again.** Tapping *QSO Logs* highlighted
the button and did nothing at all *(Travis AK6TB)*, or opened the menu behind the
decode list so a selection could be made but not read *(Randy N4OPI)*. Both come
from one line added in v1.9.4 to make the bars scroll sideways in portrait: it
also makes Safari treat the bar as the frame those popups are positioned inside.
That line is gone, and the menus have been moved out of the bars entirely so no
future change to the bars can reach them. Travis confirmed the diagnosis from the
other end - broken in Safari on macOS, iOS and iPadOS; fine in Edge and Chrome.

**"Check for updates" no longer says you are up to date when you are not.** A
check asks GitHub and takes a few seconds; both the Tab5's update window and the
browser's version label were repainting the *previous* answer immediately after
the press *(Michael KZ4LY, Samuel W7STF)*. Both now say **checking** until the
answer actually arrives.

**Background downloading is a switch.** It always was a setting, but it had no
control anywhere - the config file was the only way to reach it, which is not an
opt-out in any useful sense. It is now a checkbox in the Tab5's Settings under
**Network**, and a row in the web Settings under **Updates**. Turn it off and the
Tab5 still checks and still tells you a new version exists; it simply waits for
you to ask before spending 3.3 MB, which matters on a phone hotspot *(Michael
KZ4LY, Samuel W7STF, Steve N9SZ)*. Applying an update is a deliberate press
either way - nothing installs itself.

An automatic download now also waits until the Tab5 has been up for five minutes
and has memory to spare. Steve N9SZ saw one start moments after boot, appear to
finish, and then reboot the device back onto the old version - twice - while the
same update started by hand worked. The download is verified before it is made
bootable, so a reset during that step loses the download rather than anything
else, but starting 30 seconds into boot is the worst moment on this hardware.

**You come back from the radio's own menus where you left.** Using **Radio
menus** to check something could leave the radio on 160 m whatever band you
started on *(Randy N4OPI)*. Closing the session now puts the frequency and mode
back if they moved. If you changed band deliberately while you were in there,
that is put back too - the Tab5 cannot tell the two apart.

**Basic/Expert is remembered** across a reboot *(Samuel W7STF)*, and switching
FT8/FT4 from the web API lands on that mode's calling frequency instead of
staying on the other one's.

**Under the bonnet**, the built-in station simulator can now run FT4 - it had
three separate places that assumed FT8's 15-second slots - and its practice
stations now have signal levels that vary instead of every one reading the same.
That is bench equipment rather than a feature, but it is how FT4 and
signal-report behaviour get tested without putting a real station on the air.

### Shipped in v1.10.0 — 2026-08-28

**WSPR.** The Tab5 gains a third page, alongside the panadapter and FT8/FT4.
WSPR is a propagation beacon rather than a contact mode: you transmit a very
slow, very weak signal carrying only your callsign, grid and power, and stations
worldwide report hearing it. Over an evening you get a picture of where your
antenna and your band actually reach, at power levels where nothing else would
be heard at all. Nobody replies, and nothing goes in your log.

Swipe → now cycles **Panadapter → FT8/FT4 → WSPR**. The page shows the stations
heard in each two-minute cycle with distance and bearing, the furthest of the
session, a per-cycle history so an opening band looks different from a closing
one, and the captured 200 Hz window. Receiving is the default and is worth doing
on its own; transmitting is opt-in and, like FT8, refuses to key without your
callsign and grid.

**Its settings live in the drawer**, under WSPR, and appear only on that page:
allow transmitting, declared power, duty cycle, band hopping and whether to
publish what you hear to wsprnet.org. Duty cycle and band hopping used to be
buttons on the page itself; both are decisions made once for a session rather
than controls reached while watching spots arrive, so the page keeps only the TX
switch. Ticking two or more bands in the picker is what turns hopping on.

**Declared power is a claim, not a measurement** — the Tab5 cannot know what
your radio delivers, and every spot publishes that number worldwide into a
database other operators reason from. Set it to what your transmitter really
produces.

**The Tab5 now wakes up on the page you left it on**, including after a firmware
update. If that page is WSPR with transmitting enabled, the station resumes
beaconing on power-up — which is what a beacon is for, but worth knowing before
you leave the shack.

**Basic and Advanced.** The settings drawer's EXPERT button is now **ADVANCED**,
which names the contents rather than the reader. More usefully, which settings
appear in which view is no longer fixed: the web UI's Settings window has a
**Tab5 config** button opening a table of every setting with Basic and Advanced
ticks. Basic now holds the eight things an operating session actually reaches;
everything remains in Advanced. A firmware update that adds a setting will show
it rather than hiding it behind a layout saved before it existed.

**Two field reports from Gyula HA3HZ**, both fixed. A station you had just
worked could be called again within minutes — the decode list greyed the
callsign while the engine ignored it unless a filter was ticked, so the screen
and the machine disagreed. The automatic pickers now leave a station alone for
30 minutes after working it, whatever the filter says. And the red **FREQ BUSY**
warning had no signal-strength test at all, so a barely-audible station on the
other side of the world raised the same alarm as a loud neighbour; it is now
graded by strength, and hidden entirely during an exchange, where your transmit
tone is deliberately locked to your partner and moving is the wrong thing to do.

**The printable User Guide gains two chapters** — WSPR, and **Radio menus**, which
had a line in the contents but no chapter behind it since v1.8.4. The PDF builder
only injects a chapter where the README carries a matching heading, and neither had
one; the guide is 116 pages now rather than 107.

**Also:** the Tab5's frame rate and redraw load are now in the diagnostic log,
Bluetooth's host task moved off the display core, several task stacks were
returned to the pool, and a WSPR session no longer leaves the FT8 page tuned to
the WSPR frequency.

### Shipped in v1.10.1 — 2026-08-29

**WSPR now protects your radio's finals, and the declared power stops being a
guess.**

A WSPR transmission keys the radio for about **110 seconds out of every 120**.
Nothing else the Tab5 does comes close — an FT8 burst is about 12 seconds — and
running a QMX flat out on that cycle puts sustained heat through the PA
transistors. QRP Labs warn about exactly this case in the QMX manual, and the
radio's own built-in WSPR beacon turns its PA down for the same reason. The
Tab5's WSPR transmit is driven over CAT and never enters that mode, so it
inherited none of that protection.

**Protect finals**, on by default, turns the radio down for as long as WSPR
transmit is enabled — it sets the QMX's own *Max. PA voltage* to about 6 V and
restores your setting afterwards. Measured on a QMX at 12 V: output falls from
**5.4 W to 1.6 W**, and the heat in the PA transistors falls **76%**.

It is a full-width button that states which state it is in — green *"ON - about
1 W"*, or red *"OFF - FULL POWER, finals at risk"*. Turning protection off takes
two deliberate taps; turning it back on takes one. While it is off, the TX block
on the WSPR page reads **FULL PWR** in red, so a station cannot be left running
unprotected without it being visible.

⚠ **Protection reduces the heat in the finals; it does not remove it from the
radio.** The QMX limits PA voltage with a pass transistor, so the difference is
dropped inside the radio instead — total heat fell only 18% in the same
measurements. If you intend to beacon for hours, **feed the QMX from a lower
supply**: it accepts 6.0–12.0 V, and around 9 V leaves far less to throw away.
That is the one thing no firmware setting can do for you, and it is now in the
manual.

**Declared power is advised by measurement.** During each transmission the Tab5
asks the radio what it is actually producing and shows the answer under the
setting — *"radio measured 1.6 W last burst = 32 dBm"*. Switching protection on
or off also moves the declared figure to the value that setting normally gives.
Both are suggestions; the number is a statement about your station and stays
yours to choose. The list now runs to **37 dBm (5 W)** again: a declared power
never commanded the radio, so limiting it could only have prevented an honest
declaration.

**Also fixed:** the checkboxes in the FT8 **Options** window were very hard to
hit *(Don WB0LQW)* — the touch target was the small box alone, a tap that
drifted a few pixels was swallowed by the panel behind it, and the word beside
each box did nothing. The touch area is now much larger, the tap cannot be
stolen, and **tapping the word toggles the setting**. The WSPR settings are also
reachable from the browser for the first time, and the web and Tab5 lists agree.

### Shipped in v1.10.2 — 2026-08-30

**Bluetooth keyboards work, and two logging faults are fixed.**

- **A Bluetooth keyboard now types into every field** *(Don N2VGU)*. Pair one and it works everywhere the snap-on keyboard already did: every text field, Enter and Esc in every window, Tab to move between fields, and the arrow keys. The on-screen keyboard steps aside while a Bluetooth keyboard is connected, which is the point of having one - it gives you back the screen space it was covering.
- **A keyboard and a mouse can be connected at the same time.** Either one first, the other after, and both keep working. If your keyboard sleeps, it reconnects on the first keypress and anything you typed while it was waking is delivered rather than lost.
- ⚠ **US keyboard layout only for now.** A Bluetooth keyboard reports key *positions* rather than characters, so letters, digits, Enter and the arrows are correct on any keyboard, but punctuation on a non-US layout will not be. National layouts are coming.
- **A logged contact could be missing the received signal report** *(Gyula HA3HZ)*. If the other station's message already carried their report of you, the Tab5 replied and moved straight to the roger step - and their report, which was sitting in that very message, was never written to the log. It is recorded now. Contacts already in your log are unaffected; this applies to new ones.
- **FT4 replies no longer go out a cycle late** *(Gyula HA3HZ)*. FT8 waits for the current slot to finish decoding before it transmits, so a fresh reply lands in the right slot. That had never been switched on for FT4, which is why FT4 exchanges took roughly twice as long as they should. Now on for both.
- **The RIT indicator says what it is doing** *(Don N2VGU)*. With no offset engaged it read simply "RIT", which is easy to mistake for switched on. It now reads **RIT OFF** in grey with a line through it, so all four states - off, armed, engaged, and parked - state what they are rather than naming the feature.
- **Declared WSPR power set from the browser now shows on the Tab5.** The Tab5's own dropdown kept the value it was built with, so the two screens could disagree about a figure that is published with every spot.

### Shipped in v1.10.3 — 2026-08-30

**FT4 transmits again — update if you use FT4.**

- **FT4 would not transmit at all** *(Gyula HA3HZ)*. In v1.10.2 an FT4 transmission was held back at the start of its slot and then never sent: the countdown ran normally, the message was armed, and nothing went on the air — on a CQ and on a call alike. FT8 was unaffected throughout. Fixed, and FT4 now transmits at the start of its slot as it did in v1.10.1.
- **The FT4 reply timing from v1.10.2 is withdrawn with it.** That release made FT4 wait for the current slot to finish decoding before transmitting, so a reply landed in the right slot instead of a cycle later — and that is exactly the change that broke transmitting. FT4 replies can again be a cycle late. It needs a transmit window sized for FT4's shorter slot, which is being done properly rather than quickly.

### Shipped in v1.10.4 — 2026-08-30

**FT4 replies are quick again, and the Tab5 stops inventing an FT4 power reading.**

- **FT4 answers in the right slot** *(Gyula HA3HZ)*. FT4 now waits for the current slot to finish decoding before it transmits, the same rule FT8 has used since v0.21.0, so a reply goes out in the slot it belongs to instead of a cycle later. It should feel at least as quick as FT8. This was tried in v1.10.2, broke FT4 transmit entirely, and was withdrawn in v1.10.3 — it is back, this time with the transmit timing checked by an automatic test rather than by eye.
- **FT4 no longer reports a made-up 5.0 W** *(Gyula HA3HZ)*. An FT4 symbol is 48 ms and asking the radio for its power can take 50 ms, so the power cannot be sampled during an FT4 transmission the way it is in FT8 — and the display was filling that gap with a fixed 5.0 W. The radio's own reading was the correct one. **FT4 now shows no power rather than a wrong one**; FT8 is unaffected and still measures properly.
- **Auto-work pileup leaves busy stations alone** *(Gyula HA3HZ)*. A station who had called you could be answered a couple of minutes later, by which time they were already in a contact with somebody else — and then called repeatedly. If their last message shows them working another station, they are now skipped until they are free.

### Shipped in v1.10.5 — 2026-09-01

**The spectrum holds still while you tune across it, and a quarter of the ×1 view stops lying about where signals are.**

- **A still spectrum and waterfall.** The panadapter now behaves the way a Flex does: the spectrum and waterfall stay where they are and the VFO marker moves over them, so a signal stays put on screen while you tune towards it. It also makes the waterfall readable as history — a signal's past sits directly above its present, under the frequency it belongs to, instead of the whole picture sliding sideways every time you touch the dial. The view re-frames only when you tune far enough to need it: a dead band where nothing moves, a small push so a station sitting at the screen edge can still be worked, then a page carrying part of the old screen across so you can see where you came from. What triggers it is **your filter passband reaching the edge of the screen** rather than a fixed percentage of the view — the passband is not centred on the dial, so a percentage rule re-frames too early at one edge and too late at the other, and mirrors itself in LSB. On by default; switch it off under **Settings → Radio & display → Still spectrum**.
- ⚠ **At ×1 the display stays centred on the dial**, whatever that setting says. Holding a view still needs somewhere for it to stay while the capture window slides underneath, and at ×1 the view is already the whole 48 kHz the radio sends. Zoom to ×2 or beyond for the still display.
- **The right-hand quarter of the ×1 view was showing real signals at the wrong frequency.** The QMX's local oscillator sits 12 kHz below the dial, so the 48 kHz it delivers covers dial−36 kHz to dial+12 kHz and there is nothing at all above dial+12. The display filled that quarter by wrapping the bottom of the band into it, and the frequency scale labelled it as dial+12 to +24 — so the signals shown there were real, but about 48 kHz from where the scale claimed, and **tapping one tuned you to the wrong place entirely**. That region is now hatched and inert on the Tab5 and in the browser, with a caption saying why it is empty.
- **Leaving FT8 or FT4 could reboot the device a few seconds later.** Switching back to the panadapter tore down the decoder while one of its two decode tasks was still working on the last slot, and the memory it was reading was freed underneath it. The window is easy to hit precisely because you are going back to the panadapter: that puts the display work back on the same processor core the decoder shares, so the decode finishes more slowly at exactly the moment the teardown is waiting for it. The decoder now abandons the final slot's work as soon as you leave — those decodes were about to be discarded anyway — and the teardown refuses to free anything it cannot prove is finished with. **This bug is older than v1.10.5**; it was found while testing this release.
- **Changing band ends a contact in progress** *(Randy N4OPI)*. Switching bands used to stop the automatic picker choosing a new station but leave any exchange already running untouched — so it kept sending its next message on the new band, to a station no longer there. Changing band now ends the contact as well.
- **The WSPR transmit button has moved clear of the left edge** *(Randy N4OPI)*. It overlapped the edge-swipe strip used to reach the panadapter, so a swipe that started a little high could land on a control that keys the radio for about 110 seconds.
- **WSPR spots show the band they were heard on** *(Roy KI0ER)*, in a new **M** column. With band hopping on, a list of spots from several bands could not be read otherwise.
- **The WSPR waterfall marks a transmit cycle** *(Dirk)*. On a cycle you transmit, the receiver is stood down for the whole two minutes and there is nothing to draw — so the previous cycle's picture used to sit there looking frozen. The display now lays down its cycle-boundary marker and keeps the last received image below it.
- **The browser gets the FT8/FT4 band preset list** *(Randy N4OPI)* that the Tab5 has always had.
- **A LoTW upload now shows LoTW's own reply** *(Randy N4OPI)*. The count reported before was our count of what was *sent* — LoTW accepts a file and processes the contacts afterwards — so an upload could report success while nothing appeared in the log. The server's own message is now shown, which is what says whether anything was actually rejected.
- **The LoTW certificate can be replaced from a visible button.** Re-importing it used to need a Ctrl-click nobody would guess at, and a certificate expires about every three years.
- **A static IP address** can be set under **Settings → WiFi** — address, mask, gateway and DNS. Leave the address empty for DHCP, which is what every unit does today, so nothing changes unless you fill it in. ⚠ Get the subnet right: an address that is valid but on the wrong subnet leaves the Tab5 unreachable, and the web page is the only place to change the setting back.

### Shipped in v1.10.6 — 2026-09-01

**A release of things users found. Almost every item below came from a report on the air.**

**WSPR**

- **The waterfall no longer goes blank for two cycles around a transmission** *(Dirk DK7CVD)*. Only the transmitting cycle itself is dark now, which is the one that cannot be helped. The transmitter was being armed as much as two minutes before its slot, and the receiver stood down for that entire wait as well as for the transmission — so on a 50% duty cycle the band was going unheard about half the time it appeared to be listening. It now keeps receiving until the burst is actually due.
- **The TX button stops a transmission immediately** *(Roy KI0ER)*. Tapping it mid-burst used to do nothing visible until the end of the two-minute cycle. It now keys down at once.
- **Leaving WSPR gives the radio its power back** *(Roy KI0ER)*. With "Protect finals" on, WSPR reduces the QMX's maximum PA voltage to 6 V for the duration. That reduction was being left behind when you switched to CW or FT8, so those modes ran at a quarter power with nothing on the Tab5 to say so — it was visible only on the radio's own Protection menu. Leaving WSPR now stops any transmission first, waits for the radio to unkey, and only then restores the voltage.
- **The spot list fits the screen.** The right-hand column was running off the edge, so bearing was invisible and distance partly so. Every heading now sits directly over its own column, **M** is headed **BAND**, and a country name too long for its column is shortened rather than replaced by a two-letter code.

**Panadapter**

- **Picking a spot brings it into view** *(Roy KI0ER)*. With the still display on, a spot could land right at the screen edge — reliably, because the view only re-frames when something reaches an edge. Choosing a spot or a callsign now re-frames on it.
- **The still display holds completely still, then jumps** *(Dirk DK7CVD)*. It used to hold, then be dragged along by the tuning for a while, then jump — so the empty area at the edge kept changing size. The dragging is gone. At most half your filter width slides off the edge before the display re-frames.

**Network**

- **A static IP address that would lock you out is refused.** The Tab5 compares what you type against the network it is on and rejects an address on a different subnet, naming both. A blank mask, gateway or DNS is filled in from the current DHCP lease instead of assuming the usual home-network defaults — which is where this most often went subtly wrong. Setting one up in advance for a different network still works; it asks you to confirm.
- **A "Use DHCP" button on the Tab5** *(Michael KZ4LY)*. It appears in the settings drawer only when a static address is configured, and clears it. Until now the only way back was the web page that a wrong address had just made unreachable.

**Reliability**

- **A QMX restart could reboot the Tab5.** A power cycle while audio was streaming could catch the USB driver mid-teardown, and it stopped the device rather than carrying on. Worth knowing if you have seen this: the reboot also disturbs the radio, so what looks like the QMX wedging can be the Tab5 restarting underneath it.
- **The microSD card is handled better in three ways.** Its first write no longer collides with WiFi starting up; a failed background write no longer unmounts a card that is working; and the card is retried for an hour after start-up instead of being given up on. That last one also means **a card inserted while the Tab5 is running is now picked up**, within about five minutes, instead of being ignored until the next restart.

**Smaller things**

- A warning in the diagnostic log about the FT8 decoder "respawning" was describing entirely normal behaviour and made ordinary mode switches look like faults. It no longer does.
- The diagnostic log now says so if the device ever runs out of network connections — a state in which the web page stops answering while everything else keeps working.

### Shipped in v1.10.7 — 2026-09-02

**A release of things users found, plus one crash that had been in the firmware for months.**

**Reliability**

- **A crash that rebooted the Tab5 during FT8 is fixed, and it was our own leftover debugging code.** A diagnostic routine from earlier weak-signal development was still in the decoder, trying to open a log file **once per decoded candidate — up to 140 times a slot, every slot**. The file could never be created, so it tried again forever, and each attempt asked for a small piece of memory the device was short of. Eventually one attempt failed and the firmware stopped. It showed up as a cyan screen and a restart, usually a minute or two into an FT8 session. Two occurrences were captured on the bench and traced exactly before the fix.
- **Static IP addressing works.** It did not in v1.10.6 — the address you entered was always rejected and the Tab5 fell back to DHCP. Anyone who tried it saw it silently not take effect.
- **A timed-out contact no longer blocks the station.** When a call went unanswered the message stayed on screen until you tapped it, and while it was there the automatic answering would not start anything new. It now clears itself after 20 seconds, counting down so you can see it go, and tapping still clears it at once. On the web page it is a button you can click.

**WSPR**

- **Transmit is off every time you open the WSPR page.** It used to come back on if that is how you left it last time, which meant a session could start transmitting without you deciding to.
- **The first burst of a session can no longer go out at full power** *(Roy KI0ER)*. With "Protect finals" on, the reduction is confirmed by the radio before anything is armed, rather than the first transmission going out while the request was still in flight.
- **The countdown on the TX button counts down to a real transmission.** It used to count down to the next opportunity and start again whenever the duty cycle decided not to transmit, which made it useless. The decision is now taken in advance, so the time shown is the time until a burst actually happens.
- **The radio gets its power back after an interrupted session** *(Roy KI0ER)*. Leaving the WSPR page has always restored the maximum PA voltage, but a power cut is not leaving the page — so a session interrupted overnight could leave the radio at about a quarter power in every mode, with nothing on screen saying so. It is now restored when the radio reconnects, and only if the radio is still sitting at the reduced voltage, so it can never push one radio's setting onto another *(Michael KZ4LY)*.
- **The spot list no longer says "Listening..." while transmitting** *(Roy KI0ER)*, and the waterfall stands completely still for the transmitting cycle instead of scrolling blank.
- **The transmit controls are in one place.** "Allow transmitting" has gone from the settings drawer and from the web settings window: it set the same thing as the TX button on the WSPR page and did not track it, so the two could disagree.
- **The TX button moved to the bottom of the panel** *(Randy N4OPI)*, clear of the edge used for swiping between screens.

**FT8 and FT4**

- **The band dropdown no longer switches you to FT4 by mistake** *(Steve KX7R)*. In v1.10.6 the browser's FT4 frequency list was accidentally filled with the FT8 frequencies, so whichever preset you picked switched the radio to FT4 — and there was no way back from the browser. The dropdown now has separate FT8 and FT4 groups, and the mode shown comes from the radio rather than being guessed.

**Web page**

- **A large heading says which screen you are on** — MODE: FT8, MODE: FT4 or MODE: WSPR — matching the Tab5.
- **The FT8 page shows the slot occupancy strip and the slot countdown**, the same two the Tab5 has always had: which 50 Hz slots are busy in each transmit window, and how long the current slot has left.
- **The WSPR page has the whole left-hand panel from the Tab5**: band selection, the TX button and its state, the finals-guard voltage, best DX, stations heard per cycle, and the wsprnet publishing status. Previously it showed only the list of decodes.
- **The layout stops moving.** Both panels reserved no space, so everything shifted as decodes arrived; the receive status, decode count and controls now keep one position.

**Smaller things**

- Distances and bearings, the decode count and the receive status are all readable rather than fine print.
- The mid-QSO buttons always take their own line rather than moving depending on window width.

### Shipped in v1.10.8 — 2026-09-03

**A crash introduced and fixed in the same release cycle, plus more groups.io reports.**

**Reliability**

- **A settings-drawer scroll could crash the device.** v1.10.7's "while the drawer is scrolling, nothing else in it acts" fix called into the touch driver to force a scroll gesture to be treated as already released the moment it began, so a slider or the close-swipe could not steal it. That collided with LVGL's own built-in momentum-scroll animation running on the same drawer object: every reproduction crashed the display task at the identical point, inside LVGL's own animation-completion code, with the animation's callback pointer corrupted to a small, obviously-wrong value. A diagnostic build that guarded the crash site and logged instead of jumping into it confirmed this was one specific interaction happening every time, not a rare race, before anything was changed. The offending call is removed; the drawer's scroll-vs-tap protection is unchanged and still works, because sliders and checkboxes were never actually at risk from it — they cannot chain a touch into the drawer's own scroll in the first place.
- **The web spectrum could go on drawing against a stale frequency axis** *(Samuel W7STF)*. Spectrum data and the frequency axis it is drawn against arrive on two different channels — the spectrum over a fast stream, the axis on a once-a-second status poll — so a single missed poll after a band change or mode switch used to leave the picture looking completely normal while every signal sat at the wrong frequency. It now blanks itself and says why after a few missed polls, instead of showing a plausible lie. Not yet confirmed on the air.
- **A WSPR spot heard just before a band hop could be published to wsprnet.org under the wrong band** *(Kevin KQ4DTX)*. The upload read the dial at send time, several minutes after the fact, rather than the dial the spot was actually heard on — so with band hopping and wsprnet publishing both on, a station heard on one band could be reported on another in a public database, with no way for anyone reading it to know. It now uses the frequency recorded at the moment of the decode. Not yet confirmed on the air.

**QSO logging**

- **Restore worked-station history from a downloaded ADIF file** *(Randy N4OPI)*. An erase-and-reinstall used to leave no way back to it — restoring your settings has never touched the QSO log, on purpose, so a config restore could not help either. "ADIF restore" in the web UI's QSO Logs menu merges a previously downloaded (or any other logger's) ADIF file in, skipping any contact already logged, and marks the restored contacts as already uploaded to QRZ/eQSL/LoTW so they are not sent again.

**Web page**

- **The decode list no longer jumps up and down during an exchange** *(Randy N4OPI)*. The status box above the list grew and shrank with the message text, pushing the list below it around while you were trying to click a row. It now holds a fixed height.

**Smaller things**

- The "QMX cannot display this" caption is gone from the hatched dead-band on both the Tab5 and the browser — the hatching alone says what it needs to.

### Shipped in v1.10.9 — 2026-09-05

**The web decode-list jump, root-caused for real this time; WSPR's PA-voltage guard made reliable; a remote QMX power-cycle relay.**

**Web page**

- **The decode list no longer jumps, for real this time** *(Randy N4OPI)*. v1.10.8's fix sized the status box against one "worst case" message and still moved on an armed transmit or a busy exchange — the real cause was the box disappearing from the page entirely while idle and reappearing at full size the moment there was something to show, not its size while visible. Every place that used to hide it now leaves its space reserved and only hides what is drawn inside it, so idle and busy are the same height throughout. The countdown shown while a transmission is armed is now its own small figure that cannot be cut off by a long message, Cancel clears the box immediately with no leftover "Cancelling" text, and the box no longer runs wider than the slot occupancy strip below it.
- **The "Calling you" pileup list now ages out and clears on a band change** *(Randy N4OPI)*. It previously had no expiry at all — a caller from 17 hours earlier, on a different band, was still shown. Entries now drop after an hour, and changing bands clears the list outright, the same moment that already ends an in-progress QSO for the same reason.

**WSPR**

- **The finals-protection PA-voltage guard is now confirmed and retried, not fire-and-forget** *(Dirk DK7CVD)*. Restoring the radio's power when leaving WSPR mode was a single CAT write with nothing checking it actually landed — if that one write was lost, the radio stayed at the reduced WSPR voltage indefinitely, in every mode, with nothing on screen saying so. A background check now confirms the restore took and resends it if not. Verified end to end on real hardware: reduced 11.5 V to 6.0 V on WSPR TX, held there correctly for the whole session, and restored 6.0 V back to 11.5 V on leaving WSPR, each step confirmed against the radio's own CAT read-back.
- **The WSPR countdown no longer appears to hit zero and restart on the first transmit cycle.** The radio's PA-voltage was only asked for once the first cycle began, so a burst due right at the start of a session could be held back a cycle while waiting for that answer — the right call, but the countdown had already been shown counting down to it. The question is now asked the moment WSPR transmit is turned on, giving it the whole two minutes to be answered instead of a few hundred milliseconds.

**New**

- **A remote relay pulse for power-cycling the QMX** *(Randy N4OPI)*. "Power-cycle relay" under the web UI's Miscellaneous menu drives one of two Tab5 GPIO pins for a chosen level and duration — wire a home-automation relay to it and the QMX's PWR_ON/GND **signals**, and a remote firmware upgrade (which always needs the QMX power-cycled afterward) no longer needs someone physically at the radio. (The QMX has no PWR_ON/GND jack - those signals must be brought out to a connector of your own, so this is an experimenter feature; wording corrected in v1.11.1 after Randy N4OPI pointed out someone would hunt for a socket that does not exist.)

### Shipped in v1.11.0 — 2026-09-05

**Your QSO log, recoverable from the card it was already backed up to — and searchable on both screens.**

All of it from one report. Gyula HA3HZ chose the erase option when updating his
firmware, having first saved his log, and then found no way to get 432 contacts
back onto the device. Two of my own explanations for that were wrong and were
tested against his actual files on real hardware before the third was found: the
importer was never at fault, because his log never reached it. The microSD
archive had only ever been able to write *to* the card.

**Restoring the log**

- **Restore straight from the microSD card.** The card has always held a copy of the QSO log, and the Tab5 could only ever write to it — so recovery needed a computer, a browser, and knowing the file was on the card at all. It reads it back now: **Restore from SD** in the Tab5's own log window (no computer, which is the POTA case), or **↳ Restore from SD card** in the browser's QSO Logs menu. Both merge, so contacts already logged are skipped, nothing is duplicated, and pressing it twice does nothing.
- **The previous log is kept as `qso.prev.adi`.** The card mirrors the *present*, so a contact deleted before a restart was gone from the card too at the next start-up — which is exactly what happened on the bench while testing this, and the records only survived because a copy happened to be sitting on the build machine. Whenever the log about to be written is **smaller** than the one on the card, the older copy is kept first. Growth is ordinary logging and never disturbs it, so it holds the last larger version for as long as it takes to notice. Recover it with the file browser and **ADIF restore ↑**.
- **An import now says what actually happened.** Reporting only how many contacts were added cannot distinguish "all of these were already logged" from "not one of them could be read", and the page asserted the first in both cases. It now reports found, added, already present and unreadable. A file over the size limit gives a plain sentence rather than a raw browser error; the limit itself went from 256 KB to 1 MB (about 1200 QSOs to roughly five thousand); and an upload interrupted by a slow link is retried instead of abandoned.

**Searching and exporting**

- **Search the log, on the Tab5 and in the browser.** Any part of a callsign, country, band, mode, date, grid or park reference; several words must all match, so `ha3 20m` narrows to HA3-prefix contacts on 20 m. A search that finds nothing says so in as many words — *"so this one has not been worked"* — because that is the question the box exists to answer. The decode list already greys out a worked station, but only while that station is on the air; this asks the same question whenever you like. Country is searchable although no ADIF field stores it: it comes from the same prefix lookup the Country column shows, so the two cannot disagree.
- **The Tab5's log gains a Ref column** — the park or summit the other station was activating. Added because the search offered to find it while the list never showed it, and a column you can search but cannot see is a promise the screen does not keep. The window is wider to fit it.
- **Export just the contacts you pick** (browser). Tick rows and press **Export selected** to save them as their own ADIF file. The tick box in the header takes everything **currently shown**, so a search plus one tick gives a single day, band or park as a file. Each record is exported exactly as the Tab5 wrote it, rather than rebuilt from the columns on screen, so fields the table does not display survive the trip.

**Messages that wait to be read**

- **A finished QSO stays on screen in the browser** *(Randy N4OPI)*. `<callsign> QSO complete` in green, held until you do something else, where every other message in that line clears itself after twenty seconds. Stepping away and coming back now tells you the contact finished. Two other designs were rejected first: holding the radio in the completed state blocks the next QSO, and freezing the display misreports what the radio is doing. This is neither — it is a record that the contact happened, and the radio carries on regardless. The Tab5's own label is unchanged; it is the browser that has to cope with nobody watching.
- **Results on the Tab5 are a window with an OK button**, not a message that fades. A restore, a delete of test contacts, or clearing the whole log all report in a panel you dismiss — the outcome of something you asked for is worth reading, and dismissing it is how you say you read it. Clearing the log spells out "This cannot be undone".

### Shipped in v1.11.1 — 2026-09-05

**Decoded CW along the bottom of the panadapter, from the radio's own decoder.**

Suggested by Uwe DL8UG, who had already built it for himself and wrote in to say
how easy it was. He was right, and the reason it is affordable is that **the Tab5
does not do the decoding**: the QMX decodes CW in its own microcontroller and
hands the text to a CAT host with `TB;`, so this is one more slot in a poll that
was already running. That matters on this board specifically — the display task
is what limits it, and every previous attempt at doing CW audio work ourselves
ran into exactly that.

`TB` is in the **1.03** CAT manual as well as 1.04, so it needs no firmware
version check and works on what people are already running. Uwe's pointer was to
the 1.04 manual; the older one has it on page 9.

**The line**

- One line along the bottom of the waterfall in CW/CW-R, on the Tab5 and in the browser. A fixed green header carries the estimated speed; the decoded text follows in cyan.
- It **wraps and overwrites itself** rather than scrolling, the way the QMX's own scroll line does. Nothing slides sideways, so a callsign you are half-way through reading stays where it is — only the oldest end is replaced. Two blank columns travel ahead of the writing position; after the first wrap that gap is the only thing separating new text from old.
- The speed is **zero-padded to two digits**, so the header width never changes and the text does not shift every time the estimate crosses ten.
- Both screens draw from **one** line model in the firmware, and the device sends the line already rendered — grid, wrap position and gap included. Rendering it twice would have drifted the moment either side changed.

**The noise, which turned out to be the interesting part**

- Measured rather than guessed: 864 characters over 20 minutes of live 20 m CW. `*` was **23.6%** — the single most common thing arriving — and it is not a character at all. It appears nowhere in the CAT manual's list of what the QMX decodes, so it is the decoder's marker for a symbol it could not resolve. It is dropped outright; it can never be real text.
- Long runs of **E** and **T** are dropped too. They are the two shortest Morse symbols, so noise lands on them more often than on anything longer, and it is worst just after switching to CW while the decoder's amplitude tracking settles. Only long runs go: short ones are released, because those are real letters and TEST, BETTER and OZ1LAV have to survive.
- A dropped run leaves **one space** behind. Without it, "CQ TTTTTTTT DE" came out as "CQDE" — two words welded together. The host tests caught that one.
- E and T together are only 8% of what arrives, so the first version of this filter was targeting the wrong thing entirely.

**The speed estimate, and what it is not**

Characters per unit time on the PARIS convention of five characters to a word,
over a 30 s window. It is a **throughput** figure: it counts the gaps between
words and between overs, so it reads low during a real exchange and only
approaches the sender's keying speed during continuous sending. A true keying
speed needs element timing, and the radio hands over finished characters — the
timing is gone before we see them. Hence the `~`, and hence `??` rather than a
number when there is not enough to go on.

**Everything else**

- **Restore from SD reads both logs on the card** *(Gyula HA3HZ)*. It only ever read `qso.adi`, so putting a backup on the card as `qso.prev.adi` — the name the firmware itself writes for its safety copy — was answered with "nothing to restore", which was narrowly true and completely unhelpful. Verified by reproducing his exact steps: an 8-record file uploaded as `qso.prev.adi` now reports 33 found, 8 added, 25 already present, where it previously added nothing.
- **The Tab5's QSO log gains a Grid column**, beside the callsign, where it sits with the contact's own details rather than out with the reports.
- **The power-cycle relay's help text no longer names a connector that does not exist** *(Randy N4OPI)*: "I would really hate for someone to waste time looking for a non-existent connector or worse, connect these signals to the wrong connector." The QMX has no PWR_ON/GND jack — those signals have to be brought out of the radio to a connector of your own — so the control leads with "!Experimenter feature!" and says so. The same wrong wording was in four other places in the documentation and is corrected there too. His other question has a firmware answer rather than a hardware one: GPIO53/54 cannot float because they are held as driven outputs from boot, deliberately, so a relay cannot be closed by the Tab5 booting or being reflashed.
- **Decoded CW can be switched off** in the settings drawer under Radio, beside CW centre and the transmit offset, and from the browser's settings form.


### Shipped in v1.11.2 — 2026-09-06

- **The QSO log's search now covers the whole log** *(Gyula HA3HZ)*. The Today/All filter was applied before the search matched, and Today is the view the window opens on — so typing a callsign only found it if you happened to have worked that station today. Searching a log asks "have I ever worked this", not "did I work it today". The toggle still governs browsing when the box is empty.
- **The on-device QSO log opens in 0.13 seconds instead of 2.2** *(Gyula HA3HZ: "it takes so long for it to appear that it is not worth searching for it")*. Measuring first changed the fix: reading the file was 70 ms of that time and building the rows was the rest, so the window now builds about a screenful and adds the rest as you scroll. Nothing is capped — every record is still reachable.
- **A station could be logged with another station's grid square** *(Gyula HA3HZ)*. When an entry in the decode table was recycled for a new callsign one field was not cleared: the grid. So a new station could inherit a stranger's locator and keep it if its own messages never carried one — which is exactly a QRP contact that completes on reports and RR73 rather than grids. The callsign and grid are now captured together at the start of each QSO.
- **A grid square can be corrected by hand in the web QSO log** *(Gyula HA3HZ, who was editing them in ADIFMaster instead)*. It joins the two signal reports and the park reference as the fields that may be changed; the rest of the record is what QRZ, eQSL and LoTW match a contact on, so the log window now says which four are editable and why the others are not.
- **A download that failed partway was served as a file that looked complete** *(Gyula HA3HZ: "the website shows 220 lines of LOG data")*, with 462 QSOs in his log. It was not a display limit — the terminating marker was sent whether or not the transfer had succeeded, so the browser reported success and saved half a log. The same fault was in the diagnostic-log download and the microSD file browser; all three now abort visibly instead.
- **The QSO log list no longer shrinks as it is scrolled**, which made the last couple of contacts impossible to settle on. The list was sized by its own contents while also scrolling, which is self-referential: scrolling moves the rows, that changes the measured height, and the height changes what can be scrolled.
- **Deleting many QSOs at once no longer freezes the screen for minutes.** It rewrote the whole file once per record; it now rewrites once for the batch, on a background task, so 500 records take about a second instead of half an hour.
- **The power-cycle relay's pin, level and pulse length survive a reboot** *(Randy N4OPI)*. They were being stored all along — nothing ever sent them back to the page, so the form fell to its defaults on every load and looked like a setting that had not persisted.
- **A "Check log" button in the web QSO log** *(Don Adams WB0LQW: "I wish POTA and SOTA had a feature allowing you to test your file for syntax and completeness without submitting it for credit")*. It asks whether to treat the log as an activation, then lists what each record is missing — a callsign, a malformed date, no station callsign, a reference that does not look like one, or no reference of your own. The Tab5's Activation panel carries the same count under the contact total, so it can be read at the park. It can only tell you a record is not obviously incomplete: it cannot see POTA's rules or their database, and it never says a file will be accepted.
- **Decoded CW is mirrored to the microSD card with timestamps** *(Michael K Johnson KZ4LY)*, so a busted callsign can be resolved after the fact.
- **A choice of frequency punctuation** *(Don N2VGU)*, in the settings drawer under Advanced and in the web settings. The default is unchanged and matches the QMX's own LCD: Icom, Yaesu, Kenwood and QRP Labs all group a frequency with periods as visual anchors between MHz, kHz and Hz, regardless of local writing conventions. The alternative is US written grammar — `14,074,000`. It applies to the frequency readout, the preset buttons and lists, the WSPR band picker, the keypad and the spectrum's frequency scale.
- **"Lost contact with the Tab5" appeared over a spectrum that was drawing perfectly** *(Dave KX3DX: "I'm getting a lot of these")*. The page blanks the spectrum when the frequency scale might be out of date, so signals never appear at the wrong frequency — but it only counted the once-a-second status poll as proof the scale was current. Every spectrum frame already carries its own scale, ten times a second, so a poll that merely ran late produced the warning.
- **Spot labels on the web page carry the mode**, CW / SB / FT, exactly as the Tab5's have — and, exactly as on the Tab5, the tag is dropped when the spot mode filter is on, because then every label is your own mode.
- **Three crashes fixed.** The QSO log window could reboot the device when opened or searched; an HTTP request arriving in the second or so after the web server started could abort the firmware outright (a fault present, unrecognised, for many versions); and a stalled transfer to the WiFi co-processor deliberately restarted the device, which read as an unexplained reboot with a clean log.
- **Three tasks were within a few hundred bytes of overrunning their stacks** and have been given room. A new diagnostic reports how much every task has left, and the firmware now traps an overrun as it happens rather than discovering it later as unexplained corruption.


### Shipped in v1.11.3 — 2026-09-06

A same-evening patch on v1.11.2. Both items are someone telling me that a thing
I had just said was fixed is still not fixed, and both of them were right.

- **The power-cycle relay was held closed from boot, for anyone using an active level of Low** *(Randy N4OPI)*. He asked only that his stored settings be applied at startup; what was underneath is worse than that. The two pins were driven Low at every boot, under a comment reasoning that closing a contact should require a deliberate pulse — which is the right principle and the opposite of what the code did for an active-Low station, because Low is their asserted level. The relay therefore sat closed from the moment the Tab5 powered on until the first pulse happened to release it, on a line wired to a radio's power input. The pins now come up on the inactive side of your stored polarity, and follow it the moment you change it rather than waiting for the next reboot. The boot log states which way round it is and reads the pins back to prove it.
- **A corrected log file can now be imported** *(Gyula HA3HZ: "the corrected file cannot be installed, the previous incorrect version remains")*. Restoring a log merges on callsign, date and time — which are exactly the three fields a correction does not change. So a record fixed in another logger looked identical to the wrong one already on the device, was counted as a duplicate, and was skipped; the report said "duplicate", which reads as "already fine". An import could add contacts and never replace one, making it useless for repairing a log. Choosing "update existing records" now lets an incoming record replace the one already logged, and the result says how many were replaced. Corrected contacts are sent to QRZ, eQSL and LoTW again afterwards, since the copy held there is the one carrying the error. Callsign, date and time still cannot be changed this way — a contact with a wrong date is a different contact, and those three are what every logbook matches on.
- **The web page now tells you when it is older than the Tab5.** A browser tab left open across a firmware update keeps working perfectly — it polls, it draws, it responds — while missing every control added since it was loaded, which is indistinguishable from a feature that was never shipped. It cost a round trip with a user reporting a missing editor that was present and being served correctly. The page remembers which firmware served it and offers a Reload when the Tab5 reports a different one.
- **A diagnostic for the web server going quiet.** The socket table filling up stops the web server and the rigctld port answering while everything else — ping, the radio, decoding — carries on, so nothing on screen suggests a fault. The firmware can now name which connection is holding each of the sixteen slots, and says so on its own when the number in use reaches a new high. This is groundwork for a fault seen on a long unattended run; it changes nothing in normal use.


### Shipped in v1.12.0 — 2026-09-08

Almost all of this came from users, and several items are a user telling me that
something I had shipped was wrong.

**CW profiles** *(Uwe DL8UG: "it would be great if you could pick a profile...
it would save all the tedious fiddling on the QMX")*

The QMX holds one CW centre and one set of filter widths, and changing them
means walking two separate menus on the radio. Four profiles now live on the
Tab5 — a name, a centre frequency, and which of the eight filter widths to offer
with it — edited on the web settings page and applied from there or from a
picker in the Tab5's settings drawer. His own examples: 700 Hz with 100/200/300/400,
675 Hz with 50/150/250, 650 Hz with 100/200/300/500.

Applying one writes the radio's configuration, so it verifies rather than hopes:
each write is read back and retried, and the filter list is re-read from the
radio afterwards rather than assumed. That mattered on the first real test — the
centre write was refused and the retry is what got it there.

**The bandwidth list offers only the filters your radio has** *(Uwe DL8UG)*. The
QMX lets you enable any subset of its eight CW filters, and the Tab5 was offering
all eight regardless, so choosing one the radio did not have did nothing. It now
asks at connect. A radio that does not answer, or an older firmware that does not
know the question, still gets the full list — never an empty one.

**WSPR** *(Samuel W7STF)*

- **A DT column**, on both screens: how far into the two-minute cycle each
  transmission actually started. Nominal is +1.0 s, so a value far from that is
  the other station's clock. The decoder had been measuring it all along and
  simply never handed it over.
- **Distances follow the km/miles setting.** They were always printed in
  kilometres, on both the decode list and the Best DX panel, while the setting
  had existed since v0.18.6 and the FT8 list had always honoured it. The setting
  is also now reachable from the WSPR page, which it was not.
- **A Clear button** for the decode list, beside the publishable count. It asks
  first: the list is also the upload queue, so clearing it discards spots not yet
  sent to wsprnet.
- **One capture countdown instead of two.** The seconds one is gone; the cycle
  clock beside it was saying the same thing.
- **"xx/yy confirmed" now reads "N of M publishable"**, because the old wording
  meant nothing without explanation. It is the publication gate — a station
  reaches wsprnet only after it has been heard more than once — and it also
  answers why a site like wspr.rocks shows fewer unique calls than the Tab5
  reports hearing.
- **Point at a trace on the waterfall and it names the station**, with the tone
  and the signal report. Mouse only, since a touchscreen has no hover, so it adds
  to the list rather than replacing it.
- **The band picker is a list you drag through**, not a dropdown: touch it, the
  line lights up, drag until you are on the one you want, release to choose.
  Releasing outside chooses nothing. A dropdown commits on whatever line your
  finger happens to lift over, and getting it wrong retunes the radio.

**A CAT link that died and said it was healthy** *(Samuel W7STF, reporting that
the "Now turn on or reboot your QMX/+" prompt was back)*

A single transient USB error could stop the Tab5 receiving anything from the
radio, permanently, while the poll went on reporting itself healthy — so the
screen asked you to restart a radio that was working perfectly. Found in a
soak of v1.11.3: it fired at four hours fifty-six minutes and the link stayed
dead for the following four hours. A watchdog now forces a reconnect after five
seconds of silence.

**Tune snap is a setting again, including Off** *(Samuel W7STF, who asked
twice)*. Tapping the spectrum lands on a grid — 500 Hz in SSB and the digital
modes — and there was no way to turn it off. It is now Off / 250 Hz / 500 Hz /
1 kHz in the settings drawer under Advanced and in the web settings, defaulting
to the present behaviour. CW keeps its 10 Hz grid and tap-to-RIT still overrides
it, since neither was what anyone objected to.

**The web page**

- **Every field in a QSO can be corrected** *(Gyula HA3HZ)*, not the four the
  previous release allowed. Which record a logbook matches is a decision for the
  logbook, not something the Tab5 should decide on its behalf.
- **The spectrum above ×1 zoom had no frequency scale at all**, so clicking a
  signal tuned to the wrong place, the passband overlay sat somewhere else than
  on the Tab5, and the band-plan slider came apart as it was dragged. All three
  were the same missing answer, and the device now sends the viewport it is
  actually drawing.
- **The dB scale labels were fixed values** that were only correct for the
  default range: at −120 to −40 two of the printed labels named levels that were
  not on the scale at all. The device works them out and the page prints what it
  is told.
- **The zoom list offers ×24**, and the passband in digital modes matches the
  Tab5's.
- **A frequency typed in twice quickly no longer loses the second one**, and a
  mode or band change from the browser or from rigctld is no longer silently
  dropped.
- **The two screens showed different spots.** The mode filter was applied on the
  Tab5 and not in the browser, and the browser was sent a truncated list on a
  busy band — 20 of 116 spots were being lost.
- **A tab left in the background stops polling**, so everything on it can be
  minutes out of date the moment you look at it. It now refreshes the instant it
  is brought back to the front.

**Everything else**

- **Flat spectrum is one setting shared with the browser**, rather than each
  screen keeping its own idea of it, and the dB range controls grey out while it
  is on — flat mode ignores them entirely, so they could not do anything.
- **The settings drawer remembers where you scrolled to**, until the Tab5 is
  restarted. Flat Spectrum has moved up beside the controls it governs, and IF
  calibration has moved to the Radio group above CW centre, where it belongs.
- **Every checkbox in the drawer now reflects a change made from the browser.**
  They were read once when the drawer was built, so any setting changed from the
  web showed the opposite of the truth until a restart. There were twenty.
- **The web interface stalls for less time.** An incomplete request — a phone
  that slept mid-request, a tab closed while loading — held the single-threaded
  web server for five seconds; that is now two.
- **The diagnostic log on internal flash had stopped being written**, silently,
  and would retry a broken file for the rest of the session. It now recovers, and
  says what actually went wrong rather than a stale error from something else.
- **The decoded-CW pane is two lines** rather than one, wrapping down and then
  overwriting the first, with the overwritten text in a second colour so the
  newest character can be found.

### Shipped in v1.12.1 — 2026-09-09

**A feedback release: seven things testers reported in a day, and the remote
power-switch modification documented properly.**

**WSPR**

- **Letters on the waterfall, and an `S` column to read them by.** Every trace
  the decoder looks at gets a letter — **A, B, C… left to right by tone** — drawn
  on the carpet in the decode list's own font, with the cycle's UTC time at the
  left end of the row. The same letter appears in a new first column of the list,
  so a line of text and a mark on the waterfall are the same station. A trace the
  decoder tried and could not read is marked `?`, which is how a signal that is
  present but too weak becomes visible instead of simply absent *(from Samuel
  W7STF's request to be able to name a trace)*.
- **A `?` now has to earn its place.** The candidate finder returns up to twenty
  entries per cycle and it always fills that quota, so most of them were its own
  noise floor rather than signals — measured, in one cycle, as eight entries
  within 7 % of each other. A mark needs a score of at least twice the cycle's
  median, which leaves five or six real ones instead of twenty pieces of
  punctuation.
- **A crowded mark is left out rather than moved.** They used to be nudged
  sideways until they fitted, which is worse than saying nothing: a marker whose
  position is wrong points at the wrong signal. Decoded stations are placed
  first and never dropped.
- **⛔ The WSPR page's Band button opened the *panadapter's* band list and
  retuned the radio.** The top bar's own Band area sits above the WSPR panel and
  was winning the touch, so picking a band from it wrote an FT8 frequency
  straight to the QMX — leaving the radio on one band while WSPR carried on
  capturing and labelling spots with another. **If you have used the WSPR page on
  v1.12.0, check the band your radio is actually on.** The top bar is now inert
  and greyed on the WSPR page, except the frequency, which stays live so a beacon
  found off the standard dial can still be chased.
- **A Tab5 that woke up on the WSPR page had a live top bar anyway.** The fix
  above was applied when you swiped to the page, and not when the Tab5 restarted
  onto it — which, since the page is remembered across a power cycle, is how most
  units would meet it.
- **The dial-mismatch warning no longer fires on the page's own retune.**
- **The screenshot endpoint says when it is out of memory** instead of reporting
  an unexpected error. WSPR uses most of the PSRAM, and a screenshot needs 1.8 MB
  of it in one piece.

**FT8**

- **A reply can now make its own slot** *(Gyula HA3HZ)*. After a slot ends the
  decoder works through every candidate it found, often well over a hundred, and
  only then did the QSO logic look at what had been decoded. A message addressed
  to you could therefore sit decoded and unread while the band was ground
  through, and a reply that misses its window by any amount at all costs a full
  fifteen seconds. It now acts the moment a message for you decodes. *(This is
  not a regression from v1.11.1 — between that release and v1.12.0 there are
  exactly three changes anywhere in the FT8 code and none of them touches reply
  timing. What differs between releases is how long a decode takes.)*
- **A band change during a transmission is no longer lost** *(Randy N4OPI)*. A
  burst owns the link to the radio for its whole 12.7 seconds; a frequency sent
  into that was rejected as a garble and silently discarded, while the dropdown
  had already moved. It is now held and sent as soon as the link is free. If you
  spin through several, the last one wins.
- **The web TX tone button names the tone** *(Gyula HA3HZ)* rather than saying
  only that a tone is set.

**Elsewhere**

- **WSPR band hopping stopped whenever you looked at another screen** *(Dirk
  DK7CVD)*. A beacon's band schedule is not a property of what is on the display.
- **The decoded-CW line is cleared when you leave CW** *(Gyula HA3HZ)*, rather
  than sitting there showing text from a mode you are no longer in.
- **The CW transcript on the SD card says when it is not being written** *(Uwe
  DL8UG)*. With WiFi on, the card takes one snapshot at boot and then stops — the
  arrangement that keeps SD writes from wedging the WiFi link — and the transcript
  is written by the pass that stops. Switch WiFi off and reboot to record one.

**Documentation**

- **The remote power-switch modification is in the manual, with a schematic**
  *(designed, built and documented by Randy N4OPI, published with his
  permission)*. The relay control has been in the web UI since v1.10.9, but the
  hardware it drives was described only as "wire it to PWR_ON and GND" — and the
  QMX has no such connector to wire to. The manual now carries the whole job:
  the 2.5 mm jack you fit to the radio, the two-component optoisolator interface,
  the parts, the settings that work, and why only GPIO53 and GPIO54 are offered.


### Shipped in v1.12.2 — 2026-09-10

**A fixes release, and two of them are things earlier releases said were working
when they were not.**

**CW**

- **⛔ The decoded CW transcript was never written to the microSD card while WiFi
  was on** *(Uwe DL8UG, and Gyula HA3HZ)*. Switch it on, work a session, pull the
  card, and `cw-decode.txt` held only whatever the first few seconds after boot
  had caught. The function that writes it had exactly one caller, inside the
  background burst that stops the moment WiFi comes up — so the text kept
  accumulating in memory and nothing ever emptied it onto the card. **v1.12.1
  "fixed" this by adding a warning that said it was not happening.** It now
  writes on the same 30-second cycle as the diagnostic log. *The fix is Uwe's,
  sent as a patch and applied nearly as written.*
- **A failed write no longer throws the text away.** The card write took the
  characters out of memory before it knew whether the write had succeeded, so a
  single momentary card error discarded them for good. They now stay in memory
  until the write has actually landed, and a run of failures is reported in the
  file rather than passing silently.
- **A restart no longer welds two sessions onto one line.** A line's ending is
  written when the *next* line starts, so a restart left the file with an
  unfinished line and the next session's timestamp landed on the end of it —
  three sessions deep, in one line, on the bench. Found by reading the file back
  after the fix above made it fill up properly.
- **The decoded CW line really does go away when you leave CW** *(Gyula HA3HZ)*.
  v1.12.1 addressed this and did not finish the job: the line is five separate
  things on screen and only two of them were being taken down.

**The microSD card**

- **The card no longer gives up for the rest of the session.** Three failed
  background writes in a row used to stop the diagnostic mirror permanently —
  sometimes within four minutes of switching on — after which nothing in memory
  reached the card again until a restart. It now waits longer between attempts,
  up to five minutes, and keeps trying. The interference this is working around
  comes and goes, so stopping forever threw away every later chance. *(Uwe
  DL8UG.)*

**WSPR**

- **The decoder was quietly costing the receiver its own audio.** Under load it
  ran on the same processor core as the USB audio service, and audio the radio
  had already sent was being lost with nothing to show for it — up to 1.4 % of
  it, which over a two-minute WSPR transmission is more than a whole symbol of
  drift and enough to stop the cycle decoding at all. Moved to the other core,
  where there is room. The decoder itself was never at fault.
- **A three-minute waterfall, and marks that stay with their own cycle.** The
  carpet now shows three minutes instead of two, every visible cycle is labelled
  with its own time, and each letter is drawn against the cycle it belongs to
  rather than drifting into open carpet. Letters appear as each line decodes
  instead of all at once at the end, the alphabet rolls on across cycles so two
  neighbouring cycles cannot both have an "A", and crowded marks step down a row
  instead of being nudged sideways onto the wrong signal.
- **Clear now clears.** The button rebuilt the display from a stale check and
  then redrew the previous text.

**Elsewhere**

- **The Tab5 wakes up on the page it was left on.** It always came back to the
  panadapter, whichever page was in use when it was switched off.
- **The manual reads properly again in the printable guide and on the device.**
  Notes and warnings were coming out as literal `!!! note` markup in the PDF and
  as unlabelled boxes on the Tab5; a bullet split across two lines in the source
  became a bullet plus a stray sentence; a sub-heading could read as part of the
  paragraph above it. The Reader also drew the page underneath itself when opened
  from the WSPR page.

**Documentation**

- **The remote power-switch schematic is corrected** *(Randy N4OPI, who spotted
  his own error and sent a new drawing)*. The jack on the interface module is a
  plain **3.5 mm stereo audio jack**; it was written up with a 2.5 mm part
  number. The jack that goes **inside the radio** is still 2.5 mm, and the
  3.5 mm-to-2.5 mm lead between them is unchanged.


### Shipped in v1.12.3 — 2026-09-10

**Everything reported in the first day of v1.12.2, and one of them was making the
web page look broken.**

**The web page freezing**

- **The spectrum stopped for up to half a minute at a time** *(Gyula HA3HZ)*.
  Writing the microSD card holds the spectrum stream while it happens, and on
  this hardware that write can take a very long time — measured on the bench at
  3, 10, 15 and once **29 seconds**, for four kilobytes. The spot list kept
  updating throughout, because it arrives a different way, which is what made it
  look like a fault rather than a pause.
  Background card writes now **wait while a browser is actually watching**, and
  go through anyway after three minutes so a crash still reaches the card. That
  makes it about six times rarer rather than gone; the underlying slowness is
  the card-and-WiFi contention this hardware has always had.
  *It was not the CW transcript added in v1.12.2, which is where I first looked
  — the diagnostic log has been doing it every 30 seconds since long before.*

**WSPR**

- **Coming back to the WSPR page no longer looks like a dead page**
  *(Gyula HA3HZ)*. A capture can only start on an even minute, so arriving
  part-way through a cycle means up to about 110 seconds in which nothing moves,
  with the previous cycle's picture still on screen. The waterfall now dims and
  says **"waiting for the next cycle — N s"** until the new one begins.
- **⛔ Band hopping no longer retunes the radio while you are in FT8**
  *(Dirk DK7CVD)*. If you had a hop list set, it kept hopping after you left the
  WSPR page and wrote WSPR frequencies to the radio mid-session. It now runs only
  while WSPR is actually receiving — which still includes having the settings
  drawer or a window open over the page.
- **The PA voltage is properly restored when you leave WSPR** *(Dirk DK7CVD)*.
  The guard reduces transmit voltage for WSPR's long key-down and puts it back
  afterwards; the "put it back" was sent once and never checked, so if that one
  command did not reach the radio it stayed reduced for the rest of the session
  and everything else transmitted at about a watt. The radio now has to confirm
  the voltage is back, and it is retried until it is.

**Elsewhere**

- **The settings drawer sits above the decoded-CW line** *(Michael K Johnson
  KZ4LY)*, instead of the CW line drawing over the top of the drawer.
- **The QSO log opens showing contacts** *(Gyula HA3HZ)*, rather than two counts
  over an empty list. The button is a straight Today / All toggle.


### Shipped in v1.12.4 — 2026-09-10

**One bug, twelve releases old: tapping a spot moved the spectrum away from it.**

- **Tap a spot after tuning away with the dial, and the spectrum and waterfall
  jumped several kHz** while the spot line itself stayed put *(found and fixed
  from the Waveshare port branch)*. The overlays were the half that worked — the
  frequency axis, the spots lane, the VFO cursor, the passband tint and the RIT
  marker all moved to the new window, while the FFT carried on extracting the old
  one. The trace was displaced by exactly the distance you had dialled away
  before the tap, which reads as the radio having tuned somewhere else — the
  worst possible shape for it.

  `still_view_follow_dial()` has five exits and four of them publish the new pan
  to the FFT. The fifth — a jump whose passband still fits the current view, so
  the display holds — set the state and returned without publishing. That is the
  exit a spot tap normally takes.

  ⚠ **Only reachable above ×1 zoom**, because at ×1 the view is the whole capture
  window and there is no pan to leave unpublished. The still display is a
  ×2-and-up feature and the fault also needs a jump whose passband still fits, so
  it survived from v1.10.6 through v1.12.3 without anyone seeing it.

  ⭐ **It was introduced by the fix for a different bug** — "a picked spot only
  re-frames when it would not fit where it is" — which was correct and added a
  new exit. The new exit was the one that did not pay. The rule now sits at the
  code: every exit that moved the pan owes a `dsp_set_zoom()`.

  Hardware-verified on the Tab5 and independently on a second board with
  byte-identical code. Nothing else changed in this release.

### Shipped in v1.13.0 — 2026-09-14

- **SelfSpotter ships to users for the first time** *(Uwe DL8UG, who wrote the whole module and sent it as a patch)*: a full-screen map and list answering "who is hearing me right now", fed from PSK Reporter, wsprnet, and RBN's self-spot feed, opened from the settings drawer. Off by default. **Land is FILLED, not just outlined**, with the coastline stroked back on top in its own colour, tuned through three rounds of live feedback ("too bright" → "eating the historic traces" → right). Trace-line colours and widths increased for the same reason (contrast against the new fill). Own scanline fill/even-odd polygon rasteriser, since LVGL 9.2.2 has none, reusing the same per-ring point budget already tuned to keep this screen from freezing.
- **Deterministic "Power-cycle QMX" sequence** (Randy N4OPI): a single relay pulse on PWR_ON only toggles the radio with no way to tell which state it left it in. The new sequence pulses off, waits, pulses on, waits, then confirms over CAT and reports the result.
- **Log audit**: steady-state diagnostic log volume cut from ~300 to ~46 lines/min on a quiet bench — several sources were logging every second or every ~75s window with nothing new to say.
- **Help-system audit**: seven real, fully-documented features (Radio Menus, Still Spectrum, FT8 Simulation Mode, SWR protection, Antenna Tune, RIT, "Release radio") had no path in from "Need guidance?" at all — wired in. Two structural bugs in the triage list fixed: the WSPR page was silently showing the panadapter's own trouble rows, and the SelfSpotter overlay (which doesn't change the underlying screen mode) was leaking whichever page it was opened from in both directions. The spot map's own access story — a removed swipe gesture, a removed opt-in setting, both replaced by an always-on drawer button — was corrected across README, the settings guide, the spot-map guide and the gestures reference, none of which had caught up.

### Shipped in v1.14.0 — 2026-09-16

- **Calibrate Power**: sweeps the QMX's *Max. PA voltage* through 45 points (1.0–12.0 V) on a **dummy load**, keying a real DiGi TX;/TA;/RX; carrier at each point (the same primitives a WSPR/FT8 burst is built from) and recording the real measured RF output via the radio's own `PC;` readback. Reached from a "Calibrate this band" / "Recalibrate this band" button under either of the two controls below, on whichever band is current. Two earlier designs were tried and measured wrong before this one: QMX SWR Tune mode scales power independently of *Max. PA voltage* (every reading low by the same factor), and a bare CW `TX;` with no audio tone produces no RF at all.
- **WSPR Declared power now fits what the radio actually does as closely as its own protocol allows.** The dropdown only offers standard WSPR dBm steps the current band's calibration genuinely reaches, and each step is labelled with the *real measured wattage* rather than the textbook figure its name implies — a step whose calibration point measures 3.6 W now reads "(3.6 W)", never a stale "(5 W)". Matching is a real classification (the nearest legal WSPR dBm step for a given measurement — the only rounding the WSPR wire format itself can carry, confirmed by reading the protocol packer) rather than a fuzzy tolerance window, so a step's label can never again disagree with why it was offered. The declared step itself is still one of only twelve legal values, so it is a close match, not an exact one.
- **The old fixed "hold the finals at 6.0 V for the whole WSPR beacon" guard is retired.** Protecting the finals over WSPR's long key-down is now simply a matter of picking a low declared level — the same choice as any other row on that dropdown — with a plain warning above 1 W instead of a guard silently acting on your behalf. The WSPR page's live "PA X.X V" readout now also states the real wattage at that voltage, and is coloured with the same red/amber/green thresholds as the Declared power dropdown.
- **General "Output power"**: a new slider, sharing Calibrate Power's own per-band data, controlling output for every mode *other* than WSPR (FT8, CW, SSB, ...) — genuinely independent of WSPR's own declared level, and hidden entirely on the WSPR page since Declared power always owns the radio there. The standalone "Calibrate Power" button that used to sit next to Antenna Tune is gone, superseded by the inline "Calibrate this band" / "Recalibrate this band" buttons under both controls.
- **SelfSpotter's callsign-to-country table rebuilt from an authoritative source** *(Uwe DL8UG)*: ~580 hand-curated prefixes replaced by ~4,100 generated from a cty.dat-style reference file, plus a new sortable **ISO** country-code column on the map's LIST tab. Costs ~74 KB of flash and nothing in RAM (the table is `static const`, living in flash/rodata) — measured by an isolated test-merge before merging for real.
- Every drawer dropdown now unfolds its full option list with no scrollbar, matching a fix the Sleep dropdown already had.

### Shipped in v1.14.1 — 2026-09-16

- **Fixed a v1.14.0 crash on tuning or on QMX power-on**, reported by Martin Howard and Rick Trommer W5NR on the groups.io list - thanks to both for flagging it quickly. `spots_any_source_enabled()` copied the whole settings struct onto a stack as small as 4096 bytes (the render task, and independently the CAT poll task - either one could be hit by nearly every frequency change), overflowing it on almost any tuning motion or the frequency update an immediate QMX reconnect sends. Fixed by Uwe DL8UG: four narrow getters reading one bool each, instead of the whole struct. Hardware-verified: tuning across the band with the spots lane actively repainting, zero crashes.

### Shipped in v1.14.2 — 2026-09-17

**General sluggishness since v1.13.0, reported by Randy N4OPI, root-caused.** SelfSpotter's
PSK Reporter feed connects over MQTT from the moment the Tab5 boots, whether or not the map
screen is ever opened. That client's background task was running at a higher scheduling
priority than the display task, with no core assigned to it - so on every incoming report it
could land on the same core as the display and hold it up. It now runs at a lower priority,
pinned to the second core, out of the display's way. Not yet confirmed fixed on Randy's own
Tab5 - that's the real test.

**A stuck "Applying..." on the web UI's find-open-slot tool, losing contact with the QMX and
needing a power cycle** (Randy N4OPI) - happened about half the time, only mid-QSO or during
a CQ run. A frequency-mode command could collide with an in-progress FT8/WSPR transmit burst
on the radio's own control link; it now waits its turn instead. The web page's warning text
was also backwards (it said the change would be refused while transmitting; it actually goes
through automatically once the burst ends) and now says the right thing, plus the Apply
button gives up cleanly after 8 seconds instead of hanging forever if this ever recurs.

**Output power reading near-zero right after Calibrate Power finishes** (Gyula HA3HZ) - a
slider defaulted to its lowest setting and wrote that to the radio the moment the drawer
next refreshed, rather than leaving the radio at the voltage calibration had already put it
back to. It now reads the radio's actual level when nothing has been chosen yet.

**SelfSpotter**: countries like Italy, Denmark and Greece were drawing as boxes on the map -
the coastline was being simplified by picking every Nth point along it regardless of shape,
which throws away exactly the points that make a small peninsula look like one. It now keeps
points by how far apart they are on screen instead, so shape survives regardless of where a
point falls in the underlying data. Pinch/dropdown zoom raised 10x → 50x. The settings
drawer's own content was taller than the panel and couldn't scroll, silently hiding the Flush
button below the visible area - fixed, and tidied (an unused heading removed, an empty
warning row hidden when there's nothing to warn about). A screenshot taken from the map now
carries your callsign, dial frequency and UTC time in its own header line, so the image is
self-describing on its own (Gyula HA3HZ) - and every screenshot download now gets a
timestamped filename instead of one fixed name.

**Colour cleanup**: CW/Digi/WSPR on the map, the Live Spots lane's mode tags and the network
drawer's spot checkboxes all now draw from one shared colour scheme instead of three
independently-drifted ones - the same "amber" no longer means three different shades in
three different places. A dim orange used for USB/LSB text was brightened; it was close to
invisible against the near-black backgrounds it appears on.

**Waterfall scroll speed** is now a real setting (1x–4x, in the Waterfall Controls drawer
section) instead of a fixed rate baked into the firmware.

### Shipped in v1.14.3 — 2026-09-17

**Fixed a v1.14.2 crash: picking a new TX tone from the web UI while a QSO or CQ run was
ARMED could reboot the Tab5** *(Randy N4OPI, reproduced 100% on two benches)*. It never
happened while actually transmitting, only while armed and waiting - the same stack-
overflow bug class that crashed v1.14.0 on tuning, this time reached from the web server's
own task rather than the display or CAT tasks. Fixed with the same technique: read one
setting at a time instead of copying the whole settings structure onto the stack.
Reproduced and confirmed fixed on the bench via FT8 simulation mode before release.

The **TX Hold checkbox not applying**, reported in the same message, was very likely the
same crash: tone and hold travel in one request, and the crash happened while processing
the tone half, before hold was ever reached. Worth confirming it now behaves once you've
updated - reads back correctly on the bench, but reported symptoms sometimes have more
than one cause.

**Also fixed: output power stuck at WSPR's level after a reboot.** Max. PA voltage is a
setting that lives in the radio, and a Tab5 reboot does not reset it - so if WSPR had
turned it down for its declared power (as low as 2.3 V, about 200 mW), and the Tab5 was
then restarted straight into FT8, everything transmitted at that level while the Output
power slider cheerfully showed the figure it was supposed to be at. Handing the power
back only ever happened when you *left* the WSPR page live; a reboot has no such moment.
The radio is now told the right level again whenever the CAT link comes up, which also
covers the radio itself being power-cycled mid-session.

### Shipped in v1.14.4 — 2026-09-18

**⚠ The last release that installs over the air for a while.** The one after it
reclaims 2.81 MB of flash that no partition has ever used, which means rewriting
the partition table — and an over-the-air update can only ever write the app,
never the map of the flash. That is deliberate: it is what stops a failed
download taking the layout with it. The next firmware therefore arrives as a
flasher download, over the same USB-C cable you used the first time. Settings,
memory channels and the QSO log are kept; press Enter at the flash-type prompt,
never E. Brand-new users are unaffected, because a first install already uses
the flasher and lands on the new layout directly.

**THE REBOOTS ARE FIXED.** Fifteen consecutive runs on the bench before this
change lasted a **median of 15 minutes** before a crash, the longest 35. With
it, the same bench ran **14.7 hours** with no crash record, no reboot and no
failed allocation, and was still going when it was stopped to cut the release.

The cause was internal RAM, not any one of the tasks that kept dying. Three
rarely-read arrays - the FT8 heard-station table (11,264 B), a settings fallback
(3,596 B) and the PSK Reporter batch (2,304 B) - sat in the small internal
region that USB, WiFi and the SD card all draw on for transfers. Moving them to
PSRAM freed 17,172 B of it. The DMA-capable pool went from 1,715 B free to about
11 KB and stayed flat across all fifteen hours; the internal watermark went from
0 KB to 9-10 KB. That is why the crashes appeared in unrelated tasks with
unrelated reasons: they were all the same exhaustion, arriving wherever the next
allocation happened to be.

**Opening the settings drawer cut your transmit power.** Mid-FT8 at full power,
opening the drawer dropped the radio to WSPR's declared level - as little as
200 mW - and left it there after returning to the FT8 page. The WSPR section
re-applied its own power setting on every drawer open purely to keep its own
hint label truthful, and that cost 12 dB on a different mode entirely. It now
writes only while WSPR is actually running. The same fix closed a stack-overflow
crash reachable by opening the drawer from the web UI.

**Countries are spelled out, and more stations show a distance.** The FT8 and
WSPR lists show `Spain` and `Kuwait` rather than `ESP` and `KWT`. A name that
does not fit its column falls back to the three-letter code rather than being
chopped in half - `Netherlands` shows as `NLD`, never `Netherlan`. Paying for
the width meant dropping the **BRG** column and the `s` from **AGE**; a bearing
is derivable from the distance and the map, and the country is read far more
often. Distances now also appear for stations that never sent a grid - most FT8
messages carry none, so a station heard sending a report or an `RR73` used to
show nothing. Those rows show a distance derived from the callsign's country,
marked with a leading `~`. A real grid always wins where there is one.

**79 prefixes named the wrong country.** Checked against the standard country
file rather than by eye: of its 6,310 prefixes, 973 had no answer at all and 496
named a different place. Among the wrong ones - **Taiwan reported as China**
(half its prefix block fell through), **Ukraine and Uzbekistan as Russia**,
**Guam, the Northern Marianas, American Samoa, Wake, Midway and four more all as
Hawaii**, **the US Virgin Islands as Puerto Rico**, **sixteen UK prefixes as
England** including Scottish and Welsh ones, and **ZK as the Cook Islands**
(reassigned to New Zealand years ago). About 130 entities the table never knew -
Monaco, Malta, Andorra, Nepal, Aruba, Vatican City - now resolve as well, using
the larger table Uwe DL8UG contributed.

**WSPR: two transmissions back to back.** New **Bursts per transmission**
setting beside the duty cycle, 1 to 4. The duty counts the receive cycles that
follow, so 1 in 3 with 2 bursts is Tx Tx Rx Rx, repeating. Asked for by John
W5JSS - the QMX's own beacon can do it and this could not. Default is 1, exactly
the previous behaviour.

**Antenna Tune shows power and SWR without the menu open.** The readout lived in
the menu item's own label, so watching SWR while adjusting an ATU meant
reopening the menu every time, and so did stopping the tune. There is now a
panel with SWR, watts, the seconds left on the 60-second safety stop and a STOP
button, on the web page and on the Tab5. Randy N4OPI asked for it.

**Calibrate Power stops where it should.** It used to sweep to 12 V on every
radio. On a 9 V QMX from an 8 V supply that is minutes of keying the finals at
settings the radio cannot reach, and it overrode the Max PA voltage the operator
had deliberately set. It now stops at your own Max PA voltage, shows that figure
before you start, and stops early once the measured power stops rising. Bruce
N9JCV found this, and the cut-off warning text in the same window, which is also
fixed.

**SelfSpotter: a Flush button in the header**, beside Exit, so the spot buffer
can be cleared without opening the drawer - useful on a band change.
Contributed by Uwe DL8UG. The drawer's own Flush is gone, since it did the same
thing one click further away. The header's four controls were also re-spaced
onto one shared budget: three different anchors meant inserting a control drew
it over the callsign and time line instead of moving anything aside.

**Updating is one route now.** Tap the version line, press Download now, press
Restart now. The "download updates in the background" option is gone - it had
been suppressed by a 32 KB free-heap guard for months and never actually ran, so
removing it made the behaviour match what it had always been in practice. This
release also refuses to download an image larger than its own app slot, which is
what makes the cable release above announce itself instead of failing.

---

### Shipped in v1.15.0 — 2026-09-18

**This one needs the USB-C cable, once.** It rewrites the partition table, which
an over-the-air update cannot do — that limit is deliberate, and it is what stops
a failed download taking the flash layout with it. So v1.15.0 arrives as a
flasher download, over the same cable and the same script you used to install the
firmware the first time. Everything after it is over the air again, with more
than twice the room.

There is no over-the-air image attached to this release on purpose. If you tap
the update notice it will simply say the download could not be reached — that is
the release refusing to be installed the wrong way, not a fault.

**Your settings, memory channels, QSO log and LoTW certificate are kept.** Press
**Enter** at the flash-type prompt, never **E**. Brand-new users are unaffected:
a first install already uses the flasher and lands on the new layout directly.

**What the cable buys.** The firmware had 47 KB of room left in its 4 MB slot —
about one feature from refusing to build. Dropping a third, never-used copy of
the firmware leaves two slots of 6.81 MB, with **2.87 MB free**. Over-the-air
updates keep working exactly as before, alternating between the two.

**The band-plan slider is a window you drag, not a dial you scrub.** Grab the
framed block and the whole picture travels with it — the block, the frequency
marker and the filter passband move together and stay where you let go, with the
radio following. It used to write a frequency and let the display decide where to
land, so the box sprang back the moment you lifted your finger. The grab area is
also about 8 mm tall now instead of 4, because the strip alone was never a
finger, and the filter passband fades back in twice as fast when you release.

**Your settings backup was missing thirty-one of them, including the power
calibration.** The Config download is a complete backup again: the measured
per-band power calibration, your per-band power target, the WSPR schedule and
band hopping, Field Day class and section, the activation reference, the FT8
transmit tone, and twenty more. The calibration is an hour at a dummy load per
band and was the one thing in the whole file that could not be recreated from
memory — it had never been included. Two settings, the transmit tone and its
hold, were worse than missing: the file would accept them but never wrote them,
so saving and restoring quietly reverted both.

Band names in that file are now case-insensitive, and an empty value removes a
band, so the file can be edited by hand without creating invisible duplicates.

**Three settings reached the web page** that had been on the Tab5 only: waterfall
speed, WSPR band hopping, and whether your QMX has GPS. The last is not cosmetic
— claiming it stops the Tab5 keeping the radio's clock.

**WSPR will not beacon while the radio is in split.** In split the radio
transmits on VFO B while still reporting VFO A, so every spot you publish names a
frequency your signal was never on. The Tab5 now asks the radio before each
transmission and holds the burst with **TX held - radio is in SPLIT, clear VFO B**
on the screen. It will not clear it for you — that is your setting, and on the
QMX it cannot be cleared over the cable anyway.

**The WSPR transmit block was unreadable.** Red text on an orange background
measures 1.15 to 1 for contrast; it is black on orange now. The same block
sometimes kept the orange of a finished transmission while merely counting down.

**The on-screen keyboard came back on a second tap.** Tapping a text field that
was already selected did nothing, because the keyboard was tied to a field
*gaining* focus. Reported by Samuel W7STF; it affected nine fields across seven
windows.

**A missing SD card says so.** The card indicator is crossed out in grey when no
card is present, and tapping it opens a page explaining what a card is for. A tap
on the bottom bar used to open the updater wherever you touched it.

**The WSPR transmit schedule is two plain counts.** "1 in 5" meant different
things to different people, so it is now the number of transmit cycles and the
number of receive cycles in a group that repeats — with the result written out in
words underneath as you change it.

---

### Shipped in v1.15.1 — 2026-09-19

**WSPR was deaf on a busy band, and the reason was memory - not the band, not
the antenna, not the decoder.** wspr_find_candidates() needs ~2.3 MB of FFT
scratch and entering the WSPR page left it ~2.1-2.9 MB of PSRAM, so it lost
that toss most cycles and reported it as "0 candidate(s)" - indistinguishable
from an empty band. Three changes: the failure now returns WSPR_CANDS_NOMEM and
is logged at ERROR with the actual figures, the scratch is allocated once
instead of per cycle, and WSPR_PCM_SLOTS went 2 -> 1. The second ping-pong
buffer was 2,812 KB bought to allow capturing while the previous cycle decodes,
which the timing never needs (a decode is 30-45 s of a 120 s cycle). Measured
on 40 m where the same band had decoded nothing all afternoon: 3, 4, 2, 4, 4,
3, 2 across seven consecutive cycles, with DROPPING: 0 proving one buffer is
enough.

⛔ A wrong turn on the way, recorded at the code: nfft was halved 131072 ->
65536 to shrink the scratch on the strength of a 5/5 host-test pass. That
script's own header says it checks CORRECTNESS, NOT SENSITIVITY. Reverted
within the hour - and the harness passing at both sizes is the proof it cannot
see that change at all.

**The diagnostic download was destroying the log it fetched.** GET /api/log
calls diag_log_clear() after a successful send, so a failed transfer takes the
evidence with it - and the page was firing both files 600 ms apart at a
single-worker httpd while the spectrum WebSocket streamed. John W5JSS reported
it as a browser problem three times; what reached us was a corrupt binary file
because there was nothing left to send. Now sequential, with pauseWs() held for
the duration and a real error message.

**The spur remover was writing stale frequencies over the WSPR dial.** A
measurement begun on the panadapter was still running when the WSPR page was
opened; the page pushed 14.0956, and the spur map then "restored" 14.074 over
it - so the beacon listened, and would have transmitted, on the FT8 frequency
while every spot named 14.0956. Three faults behind it: it ran on pages where
its own suppression never applies, it assumed the dial it was handed was still
current across a multi-second average, and cat_set_frequency_forced() is forced
against the RATE LIMITER only - a write issued while a burst owns the pipe is
parked and still returns ESP_OK. cat_poll_is_paused() and
cat_cancel_pending_freq_if() exist for that now.

**WSPR refuses to beacon on an uncalibrated band.** The declared power is
inside the transmitted message, so a burst on a band whose voltage cannot be
priced tells the world a figure we know we cannot back - measured at 3.8 W
while declaring 1 W. The refusal happens at the button, not at the burst, so no
countdown is promised that cannot be kept. And the page never prints a bare
"PA 12.0 V" again: a voltage with no wattage beside it looks like an answer and
is not.

**Calibrate Power warns when the radio is turned down** (Rick W5NR). It caps
the sweep at the operator's own Max PA voltage, correctly - but his QMX+ was at
6.00 V, which is exactly the old WSPR guard's target, so the sweep measured a
600 mW ceiling on 20 m and every reconnect held him there. The pre-Start line
did say "Sweeps 1.0-6.0V" in plain grey; below 10.0 V it now says "Radio max is
only 6.0V - raise it first!" in amber.

**One column order across all three lists**, capitalised, so the eye lands in
the same place on every screen. The SelfSpotter list gains GRID - the locator
the reporter actually sent, kept as a string rather than re-derived from
lat/lon, which would hand back the square's centre. TONE and DT were asked for
and are deliberately absent: no feed reports the audio tone, and DT exists in
one source of three.

**The WSPR panel loses STATIONS PER CYCLE** and spends the 82 px on air rather
than content, the Clear button is Flush, and the tone picker explains itself in
two lines. The uncalibrated notice waits until transmit is actually asked for -
an operator who only listens is not shown a transmit problem.

⚠ Still open: cycles that find 20 candidates on the right frequencies and
decode none of them. It predates this release and none of the above touches it.

---

### Shipped in v1.16.0 — 2026-09-21

**Tab5 Audio Decoding (Beta) + Pause Button.**

- **Panoramic CW Split** — Real-time frequency-based station separation in CW. Two stations pan left/right across the stereo stage with three live-tunable controls: Pan Width (frequency spread), Pan Blend (dry/wet mix), and Overlap (frequency range per station). All tunable during the QSO without reboot or mode change. Confirmed on air and ready for field testing.

- **Binaural CW** — First-generation audio separation. Works best with bandwidths 300 Hz and above; do not expect good separation below 200 Hz (fundamental audio bandwidth constraint, not an algorithm issue).

- **Resource Management window** — Tap and hold the top bar in the Panadapter view to open. Shows current resource usage and headroom. Audio features consume finite FPGA and memory resources; not all can run simultaneously. Users toggle audio, spectrum, waterfall, and decode on/off to balance the load.

- **Pause Button** for mid-QSO — Skip one transmission to check if the QSO slot is still open, then resume with the same message. Shown in the mid-QSO button row (alongside Re-send / RR73 / 73) during active FT8/FT4 exchanges (WAIT_RPT / WAIT_ROGER / WAIT_RR73).

- **Calibrate Power now sweeps the full 1.0–12.0 V range** on every radio, and puts your *Max. PA voltage* back when it finishes. It used to stop at whatever that setting held. The trouble is that Declared power, the Output power slider and WSPR all write that same setting, so the figure in it is usually one this app put there rather than a limit you chose — one station calibrated a 600 mW ceiling because a WSPR session had left his radio at 6.0 V, and every reconnect re-applied it *(Rick W5NR)*. What protects a radio that cannot reach the top of the range is the measured plateau: the sweep stops early once the power stops rising. ⚠ **This line was added on 2026-10-12.** The change shipped here and was recorded in no release entry, so the manual went on describing the old behaviour until Bryan N0LUF asked why the window announced 12 V when he had set 10.

- **Audio is BETA** — First-generation implementation subject to further development. Real-world feedback shapes the next iterations. See [Audio Features](docs/mkdocs/guide/audio.md) for detailed docs, bandwidth requirements, limitations, and future work (web I/Q streaming to your PC for local audio processing).

All audio and UI changes tested on hardware. v1.16.0 includes the taskLVGL PSRAM fix (internal RAM 7 KB → 50 KB) from v1.15.4 soaked overnight on the dev bench.

### Shipped in v1.16.1 — 2026-09-22

**The resolving release: everything reported against v1.16.0 in its first day, plus one thing v1.16.0's own notes promised and never shipped.**

- **Pause button was never visible** (Randy N4OPI). It was built, wired and announced — and placed on a second row at y=610 when the left pane's content height is 600, so it was drawn outside the panel. Now the fourth button in the mid-QSO row, all four equal-sized and spanning the full column width. It also now appears **while calling CQ**, which is where Randy looked first: skipping one CQ call to listen is the manual form of the automatic listening slot, and refusing it there was an arbitrary limit.
- **Pause then did nothing when pressed.** `on_tx_complete()` re-arms the next message the instant a burst ends, so it is already ARMED for the whole listening window — exactly when somebody reaches for Pause. The flag was only read inside `rearm_current()`, below four early returns. The capture showed 7 presses, 1 consumption, 6 transmissions. Now the armed request is disarmed too, the flag is consumed above every other guard, and the button reads **Paused** in black on amber while armed.
- **A slot skipped by Pause no longer counts toward giving up on the contact.** The partner has nothing to answer, so the quiet slot looked like being ignored. The busy-partner hold already set the precedent ("not counting a miss").
- **The three panoramic CW controls had no user interface at all** — `pan_width`, `pan_blend` and `pan_overlap` existed only as a JSON action, while the release notes described them as adjustable while listening. Now real sliders in Resource Management, under Binaural CW.
- **A Gain control for the audio level** (Samuel W7STF, Bruce N9JCV). The low volume was the AGC's gain ceiling, not the volume control, and nothing could reach it. All four settings persist to NVS and are carried in a config backup; a config import applies them live.
- **SSB was unintelligible while CW was clear** (Gyula HA3HZ). The AGC runs on the 6 kHz decimated stream and its attack/release were never rescaled — 24 ms and 1.2 s instead of 3 ms and 150 ms, exactly the decimation factor. Every syllable onset clipped before the gain moved, then stayed ducked. ⛔ This fix existed before and was reverted for "no confirmed difference" — against CW clicking, the one signal that cannot exercise an AGC's rate.
- **WSPR transmit schedule anchored to UTC** (John W5JSS). A 20-minute schedule walked from the 0 and 2 minute marks to 2 and 4 after several hours. The period arithmetic was correct; the model was not — the next group was rolled from wherever the last one ended, so any missed cycle, clock step or restart re-anchored it permanently and silently. Now derived from the cycle index, so it cannot drift. Verified on the bench at 1 W: three transmissions, all exactly on the grid.
- **Resource Management layout** — Binaural CW grouped with RX Audio, the network feeds grouped together, and disabled sliders now visibly dimmed (`LV_STATE_DISABLED` blocks input but does not dim a slider, so they refused touches while looking live).
- ⚠ **Documented, not fixed: switching the QMX on while the Tab5 is still starting** starves its internal heap for the whole session — the web interface may become unreachable, and a crash is likelier. Wait until the spectrum is running and WiFi shows a network. Added to Quick Start and Troubleshooting.

Audio and binaural CW remain a **declared beta**.

### Shipped in v1.16.2 — 2026-09-22

**The audio is finally listenable, and a good microSD card is no longer thrown away. Four measured root causes, and three hypotheses that died on the way.**

- **RX audio break-ups were a CLOCK MISMATCH, not CPU load.** Measured: the QMX delivers **47,885 pairs/s** over USB while the ES8388 plays exactly **48,000 samples/s** from the Tab5's own oscillator. Nothing reconciled them, so the DMA ring lost ~115 samples a second; a descriptor is 320 frames (~6.7 ms), so one came up empty roughly every 2.8 s and `auto_clear` filled it with **zeros, silently**. Every counter read clean — `I2Sovf` flat, `read to=0`, `clips=0`, `gap n=0` — which is why a year of CPU work never found it. Almost certainly also the "chirp every 4-5 s on a silent band" recorded in `rx_audio.c` long before. Fixed by holding the output at exactly `DSP_SAMPLE_RATE_HZ` against the wall clock, duplicating or dropping one sample pair per frame when the running total drifts a whole pair — one pair in ~420, ~21 µs of correction per second, self-tracking. ⭐ **Ask "are we feeding 48,000 samples a second?" before measuring anything about CPU.** Three hypotheses were flashed and falsified first: a 1 Hz debug log on `fft_task`, the I2S TX interrupt landing on core 0, and the write-duration counter (which measures the *design* — the blocking write IS the pacing mechanism).
- **A peak limiter after the AGC.** The AGC normalises to 30000 of 32767 — 92% of full scale — so every signal arrived near maximum and anything faster than its ~3 ms attack hit the hard clamp as clipping: loud *and* harsh. 17,692 clips were measured in one evening. ⛔ The fix is deliberately **not** a lower `agc_target`: Samuel W7STF is on the same firmware asking for more volume. Instantaneous attack, ~250 ms release, threshold 26000 (~2 dB under the clamp), one gain across both ears so the binaural image cannot shift.
- **LSB demodulated the wrong side of the dial** (Gyula HA3HZ). The QMX's LO sits 12 kHz below the dial, so the *sign* of a baseband offset says which side you are on. `filter_params_for_mode()` had only the positive case, so LSB played whatever was mirrored opposite the station. `ui.c`'s `compute_passband_edges_hz()` had the LSB edges right all along — the spectrum drew the correct passband while the audio listened elsewhere. ⚠ CW-R is the same shape and is **not** addressed: whether the QMX inverts the IQ itself there is not something the code can say.
- **A mounted microSD card was declared removed** (Dennis WN4FLA). The card mounted, `README.txt` wrote successfully, then the first append to `qmx-log.txt` returned EIO; five retries, `unmount("write failures")`, and because WiFi was up the no-card branch latched for the session. Measured across 547 boots: every `"wb"` file wrote fine on the same mount (README 265/265) while every append failed, and the card remounted **267 times** and failed again each time with 100 KB of DMA free. **The long-lived log handle was opened too early in `try_mount()`** — before `write_readme()` touched the volume. Opening it last fixes it. ⚠ What invalidates it inside FatFs is **not established**; the exFAT `fs->dirbuf` lifetime is a suspicion only, and it would explain why Gyula's "format it to FAT" advice worked.
- **The diagnostic log's 5 MB rotation was unreachable on every WiFi unit.** It lived only inside `mirror_diag()`, which stops seconds after boot at `park_snapshot()`; `mirror_diag_slow()`, the only writer afterwards, had no rotation at all. Worse, the rotate is what *frees* space and it was gated behind a successful write. The mount now reports free space on the first write failure.
- **`render` moved from core 0 to core 1.** `cpu_owners` with `ui_dev_canvas_hide()` showed `taskLVGL` 66.7% / `render` 13.5% with the canvases shown and 33.9% / 44.3% with them hidden: render *takes* 13.5% and *wants* 44.3%, starved by `taskLVGL` at priority 5 above it. Core 0 was being asked for **~134% of itself** while core 1 idled at 81%. Safe where the falsified `taskLVGL` move was not — priority 3 is below `fft_task`'s 4, and render touches neither LVGL nor `display_lock`. Result: `idle0` 0.0% → 11-14%, I2S write max 185 ms → 33 ms. It did **not** fix the break-ups, because they were never CPU.
- **Pause reached the web UI** (Randy N4OPI, who works his station remotely and rarely touches the Tab5). Dispatched to the same `ft8_qso_pause_next_tx()` the Tab5 button calls. It is now a **toggle**, it reports its state through `/api/status` so the browser button can paint itself, and both screens use play/pause transport glyphs — icon only and 32 px on the Tab5.
- **A pause no longer eats the QSO timeout** (Gyula HA3HZ). The v1.16.1 grace forgave exactly one slot, which only balances a single press; `register_miss()` now forgives per pause and also while a pause is still pending.
- **Reboot the Tab5 from the web UI** (Randy N4OPI). The body already existed as `ota_reboot` and was simply unreachable without a pending update.
- **KM and AGE overlapped by 10 px** on the FT8 decode list (Gyula HA3HZ) — measured from the constants, both columns moved into the unused right margin, neither narrowed.
- **A 1 Hz `ESP_LOGI` removed from `fft_task`**, the audio ring's sole consumer. Its own comment claimed it was "never in normal use"; the operator sits at ×2 zoom, where it fired every second.

⚠ **Known:** audio still stutters while a browser has the panadapter open — core 0 has only 11-14% idle with the radio streaming and the WebSocket push tips it over. Measured, and next. Audio and binaural CW remain a **declared beta**.

### Shipped in v1.16.3 — 2026-09-23

**The audio fix that v1.16.2 was supposed to be, every audio control on one page, and three things that were quietly lying about their own state.**

- **The crackle is actually gone — and v1.16.2's "fix" was still audible.** That release shipped the first of five attempts: a spliced sample once per frame, measured afterwards at **31.3 dB SNDR against 113 dB clean**. Four more attempts followed, each found only by ear after flashing. The real fault was not the rate arithmetic at all: `s_out` carried **one pair of headroom**, sized for the old spliced corrector, while the continuous resampler needs ~2.5 extra samples to stretch an ordinary frame — so the output cap was hit on *normal* frames, not edge cases. Worse, the phase accumulator decremented unconditionally afterwards, including when the cap rather than the phase had ended the loop, driving it negative so the next sample **extrapolated** far outside the real waveform and compounded every frame. That is why it appeared on a silent band with no signal to distort. Fixed with 64 pairs of real headroom and a decrement gated on the interpolation genuinely finishing. ⭐ Found by reading the whole modified block end to end rather than simulating the rate maths a fifth time.
- **All four RX audio controls are now in one window.** RX Volume moved out of the settings drawer into **Resource Management**, beside the AGC controls that decide the same audible result — "it is confusing to have it two places". ⚠ The drawer's RX Audio section is gone completely, **including its on/off box**: Resource Management (long-press the top bar) is now the only place to switch RX audio on or off.
- **"Gain" is renamed AGC Ceiling, and its range reaches 1500.** It never was a plain gain — it is the ceiling on the AGC's own weak-signal boost — and the wrong name led to a request for "an AGC to replace the simple Gain" when the AGC was already what that slider drove. 800 → 1500 because the Tab5's internal speaker wants more headroom than the old ceiling allowed.
- **AGC Attack (1–50 ms) and Release (10–500 ms) are adjustable for the first time**, in milliseconds rather than raw per-sample coefficients. Both persist and travel in a config backup.
- **A GPS that locks late is no longer invisible for the whole session** (John W5JSS, and reproduced here). Auto-detection ran **once**, about 45 seconds after boot, and latched its verdict — a receiver still acquiring at that instant was recorded as "no GPS" and never re-checked short of a reboot. Measured on the bench: a QMX+ with a genuine fix failed the one-shot three times and then locked, and the panadapter picked it up **25 minutes after boot**, which the old code could never have reached. Retrying is safe because the existing guard already refuses to treat a clock the Tab5 itself set as evidence of GPS.
- **WSPR gives the radio back the mode it borrowed.** WSPR must transmit in DiGi, so arming switched the radio there — and nothing ever switched it back. On a scheduled beacon the mode was overwritten every cycle and simply left, and since the QMX keeps the mode in its own memory it then powered up in DiGi too. Reported as "the mode is always waking up in DiGi", which reads like a setting failing to persist; it was the opposite. Every path that ends a burst now restores it, and only when WSPR was the one that changed it. ⚠ **Not tested on air** — it builds and every exit path is covered by inspection, but no WSPR cycle has been watched through with it in place.
- **The Preferred network field is reachable** (Randy N4OPI, who runs a DMZ alongside a house network). The Tab5 remembers up to six networks, but the fallback always took whichever was **loudest**. Set a preferred SSID and it wins whenever it is reachable; leave it empty and nothing changes. Checked on every fallback, so it wins again the moment that network returns. ⚠ Not carried in a config backup — set it per unit.
- **The SD dot reports whether writes are landing, not whether a card mounted.** It went yellow about ten seconds into any WiFi session and stayed yellow for the rest of it, whatever the card was doing — identical on a healthy unit and on one where every write failed for 53 minutes. Green now means a write succeeded within 90 seconds, yellow means none has, grey with a stroke still means no card. 90 s is three missed 30 s cycles, so one bad cycle followed by a good one does not flicker it.
- **Documentation corrected against the code**, not recollection: the Audio page described Resource Management as showing "current resource usage, available headroom and warnings", none of which it has ever displayed, and named a "CW Audio" control that does not exist.

⚠ **Known and unfixed: audio breaks up while a web page is open.** Measured this cycle — LATE I2S writes roughly triple with a browser attached (4/450 → 10-11/450 frames), same bench, same firmware, sequential capture. A promising cause was tested and **disproved**: `ws_push_task` shares priority 3 with `rx_audio_task` and `render_task` and is not pinned to a core, but pinning it to core 0 raised core-1 idle from 25% to 40-47% and made LATE writes *worse* (20-24/450). Close the web page if you need clean audio.

⚠ **Known: on a unit with WiFi on, SD writes stop within about 30 seconds of boot.** The `MALLOC_CAP_DMA` pool collapses once WiFi comes up — measured 58 KB free / 31 KB largest block at mount, 83 B / 20 B seventy seconds later — and every SD open then fails with EIO. The boot snapshot always lands; nothing after it does. This is why the SD dot change above matters. Not fixed.

Audio and binaural CW remain a **declared beta**.

### Shipped in v1.16.4 — 2026-09-24

**Four faults found by operators in their own shacks, the headphone jack behaving as everyone expected it to, and the memory measurement that finally explains the SD card.**

- **A station answering your CQ is now answered in the very next slot — every time, not half the time** (Gyula HA3HZ). Decoding is split across both processors, and only one half was permitted to interrupt the slot when it spotted a station calling you. Which half happened to find your caller was chance, so the identical situation replied immediately about half the time and a full 30-second cycle late the rest. That is precisely what he reported — *"sometimes it works well, other times the transmission is delayed"* — and the variability was the fault itself, not noise around it. The decision point now serialises properly and either half may take it. Verified on the air over three contacts, every message going out in the immediate slot, including one where both halves genuinely raced for the same decode.
- **Waiting for a busy station is capped at six minutes, as it always claimed to be.** When the station you called is working somebody else the Tab5 stands by rather than transmitting over their exchange — correct, and documented as ending after about six minutes. It never did: the counter reset instead of latching, so it could wait **over half an hour**. Worse, every held slot cancelled the call it had just queued, so it never got back to calling them either. One defect, both symptoms — the sluggish answer *and* "it continues to wait rather than calling again after an RR73", which Gyula correctly suspected were the same thing.
- **Headphones silence the internal speaker** (Roy KI0ER). Sound used to come out of both at once. The speaker and the jack share the same codec output, so no amount of register work could separate them — the speaker's amplifier is what had to be switched, and its control line is recorded in exactly one comment inside M5Stack's own board support code. Plug in, the speaker goes quiet; unplug, it returns.
- **Resource Management is now called Audio Settings, and has a door of its own.** It is volume, AGC, binaural and the panoramic split — the old name described the mechanism rather than the purpose. It now opens from a button in the settings drawer, directly below SelfSpotter. The top-bar long-press still works, but it shared its area with the Band, Mode, BW and Frequency pickers, so it was easy to open the wrong thing.
- **Preferred network actually decides which WiFi you join** (Randy N4OPI). Introduced in v1.16.3, it was consulted **only after two failed connects** — so it worked when your usual network was down and did nothing in the case it was written for: both up, the usual one answers first, and you wanted the other. It also needed a reboot. Now read when the Tab5 connects, and saving it moves the unit immediately. Separately, typing a **Network name** with the password left blank silently discarded it, although that field tells you to leave it blank to keep the stored password. Both fields now list the networks your Tab5 actually remembers, which nothing had ever shown.
- **The FT8 transmit tone saves from the settings page.** It answered *Saved*, wrote the value down, and never told the radio — bursts kept going out on the old tone until a restart. Found on the bench while setting up a test, and audited across all 64 settings on that page; it was the last one of its kind.
- **A restart caused by a power brownout says so** (Samuel W7STF). His unit rebooted repeatedly while listening and he reasonably suspected the hardware; his diagnostic logs carried **ten brownout resets** — the supply rail dipping below the processor's own threshold, which is not a crash and not a fault in the Tab5. The firmware had identified every one of them and written it only to a log file nobody reads until they think to send it. It is now on screen at start-up, and in the web status.

⭐ **The SD card was never the problem.** The recurring *"SD dot goes yellow and writes stop"*, going back to around v1.16.1, is now root-caused: the card driver is **refused a memory buffer** — `esp_dma_capable_malloc` fails in the same millisecond as the mirror failure — so the write never reaches a card that is mounted and perfectly healthy. This is why reformatting, reseating and replacing cards has never helped anyone.

⭐ **And the memory it is short of is now measured.** Every diagnostic log opens with a start-up ledger showing what each subsystem takes. The audio output stage alone accounts for **46.5 KB** of directly-transferable memory and halves the largest unbroken block from 92 KB to 46 KB — and it is that second figure the card driver and Bluetooth actually fail against. The same shortage silently prevents **Bluetooth** starting when it cannot get a contiguous 24 KB, which is why the symbol can read grey with the box still ticked. Diagnosed, documented, **not yet reduced**: the remedy trades against audio buffering depth and deserves a soak rather than a hurried change.

⚠ **Still unfixed and honestly stated:** audio breaks up while a web page is open (close the page while you listen), and with WiFi on the SD writes stop for the reason above.

Audio and binaural CW remain a **declared beta**.

### Shipped in v1.16.5 — 2026-09-25

**The decoder stops taking two slots to do one slot's work, three things operators asked for while operating, and a crash nobody had hit yet.**

- ⭐ **Decoding is two to three times faster, and stops dropping stations on a busy band.** On a crowded band a slot's decode was taking **11 to 14 seconds** — longer than an FT8 slot and nearly twice an FT4 one — so the answer to the message that decides your next transmission routinely arrived after the moment to send it had passed. The cause was not the decoder. Work is split across both processors, and the split was decided **before either had run**: half the candidates each. On this board the second processor also carries USB, WiFi and the whole display, and measurement put it at **0.1% of its own capacity** while drawing the spectrum — so one half finished in 1.4 seconds and then waited nine more for the other. The work is now taken as each processor becomes free, and the slower one is left out entirely when it is contributing nothing. Measured on the same saturated band: **11-14 s → 2.7-5.9 s**, **nothing dropped** where 56-68 candidates per slot were being abandoned, and **3-15 stations decoded per slot instead of 0-3**. An FT4 decode now finishes inside its own 7.5 second slot, which it could not do before.
- **FT4 stops listening to an empty slot before deciding what to say.** FT8 has cut its capture short since v1.14 so the decode can run and the reply can be armed in time; FT4 never got it, for no reason beyond the report that prompted it having come from an FT8 operator. FT4's transmission ends at 5.0 seconds of a 7.5 second slot, so **2.5 seconds of silence** were being recorded before the decode could even start, landing the result about 2.0 seconds into the next slot against a 2.06 second deadline — every reply within 60 milliseconds of missing its turn. Now cut at 5.6 seconds, the same one-guard-past-the-signal rule FT8 uses.
- **Pick your next station while the closing 73 is still going out** (Randy N4OPI). Clicking a caller during that window answered *"Busy: working …"* and threw the choice away — and because the exchange is settled by then but not finished, that window is most of a minute, long enough for the station to disappear from the list. The choice is now held and acted on the moment the machine is free. It remembers the callsign rather than the prepared message, so the reply is built fresh when it is actually sent. The same applies to **Auto Pounce** on the Tab5 itself.
- **A station that calls you out of the blue now starts a full automatic QSO** (Randy N4OPI). It armed a single message and left the rest of the exchange to be clicked by hand — the automatic sequencer ran only when answering a CQ. That was backwards: someone calling you while you are in another exchange is exactly the case where nobody is at the screen. Closing messages still go out on their own, as before.
- **AGC presets — Fast, Med, Slow and Off** (Samuel W7STF), in Audio Settings, with the sliders remaining as the Custom setting. Fast suits CW, Slow and Med suit SSB. **Off** is a genuine bypass and not simply a very slow setting: the gain law follows the signal at every attack and release value, so Off pins the gain at the AGC Ceiling and that slider becomes a plain manual gain. ⚠ Worth knowing what to expect: the AGC only begins regulating once a signal is strong enough, and below that it already sits at the ceiling — so on a quiet band every preset sounds the same, correctly. The difference is heard in the noise between signals when the band is busy.
- **The WiFi page says which network you are actually on.** The fields show the credentials that are *stored*, and a Preferred network joins without changing them — both correct, and together they meant the page could name one network while the unit sat on another, with nothing to explain it. It now shows the live connection, and warns when a preferred network will take over at the next restart *(Randy N4OPI, who spent a reboot working out why)*.
- **Switching between FT8 and FT4 could crash the unit.** The monitor buffers were freed after a four second wait whether or not the decoder had finished with them — and on a busy band it had not, because a decode there takes longer than that. The wait expired, the memory went back, and the decoder carried on reading it. Non-deterministic, which is why it survived: the same session switched successfully at one moment and panicked at the next. It now waits properly and, if the decoder will not let go, stops feeding it and tries again on the following slot rather than freeing anything.
- **One bad reading no longer switches the speaker.** The headphone detector is a single reading on a shared internal bus, and it was wired straight to the speaker amplifier: measured here, one wrong sample let the speaker sound for a second while headphones were plugged in. Three consecutive agreeing readings are now required, and the jack is followed **off the audio path entirely** — which also removed a cost the audio was paying for it: late writes to the sound hardware fell from about 7% to under 2%, and the worst case from 91 ms to 37 ms. Audio is measurably cleaner than v1.16.4 even with the jack untouched.

⚠ **Still unfixed and honestly stated:** audio breaks up while a web page is open (close the page while you listen); with WiFi on, SD writes stop within about 30 seconds of boot; and the display occupies so much of the second processor that the decoder cannot use it on a busy band — the change above works around that rather than curing it.

Audio and binaural CW remain a **declared beta**.

### Shipped in v1.16.6 — 2026-09-25

**A hotfix for a crash that is older than the release it was found on.**

- **The unit could abort while sitting idle.** Found on the bench 400 seconds into an idle panadapter session on v1.16.5: a background task asked the C library for a lock, there was not enough of the small internal memory pool left to make one, and the firmware stopped. ⭐ **Not new in v1.16.5, and not caused by it** — that pool has run with a recorded minimum of zero on essentially every build since v1.16.0, and the same abort has happened twice before in other tasks. The retry already built in for exactly this case did retry; the memory never came back. **If you are on v1.16.4 or earlier you have the same exposure.**
- **What is fixed here:** v1.16.5 moved the headphone-jack check onto its own task — a large improvement to audio timing — and that task took 3 KB of the scarce internal pool. Its working memory now lives in the plentiful external memory instead. It gives back what the previous release borrowed from the margin.

⚠ **This reduces the exposure, it does not remove it.** The underlying shortage is unchanged and is measured in every diagnostic log's start-up ledger: the audio output stage alone accounts for 46.5 KB and halves the largest unbroken block. The remedy for that trades against audio buffering depth and deserves a soak rather than a hurried change.

Everything in v1.16.5 is unchanged and still applies — see its entry above.

### Shipped in v1.16.7 — 2026-09-26

**The idle abort is root-caused and fixed, and the cause turned out to be the web interface quietly eating the memory everything else needs.**

- ⭐ **The idle abort is solved, not merely reduced.** v1.16.6 gave back 3 KB and said plainly that the underlying shortage was unchanged. It was, and the unit aborted again - twice more, in the same background task, 641 seconds into one session and 401 into another. Measuring it properly settled two things at once. First, **there is no leak**: across 20.5 hours untouched, free internal memory trends *upward* by 0.07 KB per hour. Second, the pool was being emptied **24 times a minute**, for 60 to 360 milliseconds at a time, down to as little as 143 bytes - far too briefly for the once-every-ten-seconds instrument to see, which is why it had looked like a slow drift for weeks.
- ⭐ **The cause was the JSON the web interface builds.** Every status reply, every settings page, every poll from a browser assembled its answer in the scarce internal pool - 495 separate pieces of one reply, caught in the act taking **8.7 KB across 311 allocations** - while 14 MB of the plentiful external memory sat unused. It now builds there instead. Measured on the bench, same build otherwise: **24.1 memory droughts per minute became none at all in nine minutes**, and free internal memory at rest went from 28 KB to 56 KB.
- **The safety net that should have caught it was too short, and that is fixed too.** When a task cannot get a lock the firmware waits and retries before giving up. The wait was 80 milliseconds - chosen before anyone had measured how long these droughts last, and shorter than most of them. It is now two seconds, more than five times the worst case measured. Nothing was ever wrong with the task that died; it was simply the one that asked at the wrong moment.
- **A static IP address now belongs to a network, not to the unit** *(Randy N4OPI)*. Set one at home, take the Tab5 somewhere else, and the old address was still applied - so it joined the new network, had no usable route, and the status simply read **Off** with nothing to explain it. That is also a good way to lock yourself out of a unit you reach over WiFi. The address is now tied to the network it first works on: your own network behaves exactly as before, everywhere else falls back to DHCP, and the log says why. Changing or clearing the address unties it again.
- **WSPR says which band it refused, and warns before it can cost you the finals** *(John W5JSS)*. A refusal to transmit named the PA voltage but never the band, so with two bands in play there was no way to tell which one to calibrate - it cost an operator an evening. It now leads with the band and the dial frequency. ⚠ And **arming WSPR above 1 W now warns on screen**: a WSPR transmission is 110.6 seconds of continuous key-down, about nine times an FT8 slot with no gap to cool, and **turning the PA voltage down does not shorten it**. The warning existed but lived in a drawer you had to open. The QMX's own beacon runs at 1 W.
- **A refused transmission now says so on the screen** *(John W5JSS)*. A WSPR beacon that will not go out because the band is uncalibrated used to report that only to a log file nobody reads while operating.
- **The top bar follows WSPR when it retunes the radio** *(John W5JSS)*. It kept showing the frequency from before the band change.
- **The date editor moves in months and years, not only days** *(John Dusek)*. A unit that has never been online starts three years out, and stepping there one day at a time is not a repair.
- **If the headphone detector cannot be read, the speaker is turned on rather than left off** *(Samuel W7STF)*, and **the automatic mute can be switched off entirely** in Audio Settings. A convenience that cannot be verified must not be the only thing standing between you and hearing anything.

⚠ **Still unfixed and honestly stated:** with WiFi on, SD card writes can stop within about 30 seconds of boot - a separate shortage in the memory usable by hardware, confirmed again this cycle and untouched by the fix above. Audio still breaks up while a web page is open. The display still occupies so much of the second processor that the decoder cannot lean on it during a busy band.

Audio and binaural CW remain a **declared beta**.

### Shipped in v1.16.8 — 2026-09-29

**Static IP finally does what it says, a screenshot that doesn't tear, WSPR that doesn't lie about transmitting, and FT8 that doesn't forget a pileup mid-QSO.**

- ⭐ **Static IP and preferred network are now genuinely reliable — the whole story.** v1.16.7 tied a static address to the network it belongs to; that was one fix in a chain, not the end of it. Randy N4OPI spent several days running one test build after another so this could actually be nailed down, and every round turned up a real, distinct bug underneath the last one: the **Reset WiFi** and **Reset settings** buttons were erasing the wrong NVS partition entirely (WiFi credentials live in a different one than PHY calibration); importing a saved config left the static address bound to no network at all; saving *any* setting re-triggered the static-IP logic even when nothing about it had changed; and — the one that took the longest to see — switching the preferred network from the web UI **killed the very HTTP connection that had just asked for the switch**, because the reconnect ran synchronously inside the request handler that was still trying to answer it. The same bug existed a second time in the CQ-run reconnect path and got fixed there too. Underneath all of that, DHCP was never being restarted when a static IP no longer applied, and a static address could survive into a boot-time network roam it didn't belong to. None of these were the same bug wearing a different hat — each one was masking the next, which is why it took five field-tested builds to get all the way through. **It works now, confirmed on his bench**: setting a static address, switching preferred networks, and moving between them no longer needs a reboot, and a static address never follows you onto the wrong network.
- **Screenshots download as PNG, and no longer tear.** `/ss.bmp` used to stream the panel while it was still being drawn, so a moving screen came out visibly torn; it now freezes the region into its own buffer first. The web download itself converts to PNG client-side rather than handing you a raw bitmap.
- **WSPR no longer logs a burst as "transmitted" when the radio was never keyed.** A flaky CAT link could let the key-down command silently fail while the tone sequence played out on schedule — the Tab5 said "burst complete" and the radio sat in receive the whole time. The key-down is now verified before any tones are sent; a failure aborts the burst and says so on screen instead of reporting a phantom transmission. Tone-loss mid-burst is now counted too and reported as a **degraded** burst rather than a clean one.
- **FT8's "they never heard my final" re-send now tracks up to four partners at once, not one.** If you finished with station A and immediately worked station B while A was still re-sending their report, the single-partner tracking meant working B silently dropped A — no more re-sends to them, ever, even though the mechanism believed it was still helping. This is exactly the shape of a real pileup. It now holds up to four partners independently, each on its own timer and budget, so finishing with one caller and moving straight to the next no longer costs the first one their re-sends.
- **The Audio Settings top-bar shortcut is gone** *(Gyula HA3HZ)*. Long-pressing anywhere across the whole top bar opened it, which made it easy to trigger by accident while just working the Band/Mode/BW/Frequency pickers. It is still one tap away from the settings drawer, which is a deliberate, not an accidental, way in.

⚠ **Still unfixed and honestly stated:** with WiFi on, SD card writes can stop within about 30 seconds of boot. Audio still breaks up while a web page is open. The WSPR waterfall shows nothing during the wait between cycles rather than a live view of the band, unlike WSJT-X *(Samuel W7STF)* — a real feature request, not a quick one, since it would need its own continuous audio path independent of the decode capture; not attempted this cycle.

Audio and binaural CW remain a **declared beta**.

### Shipped in v1.16.9 — 2026-09-30

**With WiFi on, SD card writes no longer stop about 30 seconds after boot.**

- ⭐ **With WiFi on, SD card writes no longer stop about 30 seconds after boot** *(Gyula HA3HZ, Randy N4OPI)*. This has been listed as a known fault under ⚠ in five straight releases, and v1.16.4 got as far as proving the card was innocent without finding what was eating the memory. Both are answered now. The card sits on the SPI bus, and its driver needs a small block of a special kind of memory — the sort the hardware can transfer directly to and from — for **every single 512-byte block it moves**. It asks for that block part of the way *through* the transfer, after the card has already started sending data. When the request fails, the driver drops the chip-select with the card still mid-block, and from that instant the two are out of step: every later command comes back as nonsense, the Tab5 counts five failures in a row and unmounts the card, and that is the crossed-out SD symbol. One momentary shortage costs you the card for the rest of the session, which is exactly why a restart clears it and why it looks random. What was consuming that memory is **RX audio** — the demodulated audio on the speaker or headphones. It needs about 29 KB, and 24 KB of that was a buffer I had placed in the one kind of memory the card driver was competing for, when it never needed to be there at all. Moved to external memory, where there are 14 MB spare.
- **Measured both ways on the bench, deliberately.** My own bench never showed this fault in months of trying, for the simple reason that I had RX audio switched off — which is also why it reached two operators before it reached me. With RX audio on and the old buffer in place, the card failed in **40 seconds**, with **87 bytes** of that memory left and a largest usable piece of **20 bytes**. With the buffer moved, the same unit ends start-up with 25,791 bytes free instead of 9,215 and has been writing steadily ever since. Gyula's unit finished booting with 8,179 bytes; the reproduction here landed on 9,215, which is the same fault on the same settings.
- **Turning RX audio off is no longer the price of a working SD card.** That was the honest workaround until now, and it is not needed any more.

⚠ **Still unfixed and honestly stated:** audio still breaks up while a web page is open. The WSPR waterfall shows nothing during the wait between cycles rather than a live view of the band, unlike WSJT-X *(Samuel W7STF)* — a real feature request, not a quick one, since it would need its own continuous audio path independent of the decode capture; not attempted this cycle.

⭐ **Confirmed in the field** *(Randy N4OPI, 2026-10-01)*. Three of his units are on this release and the card works on all three. The test that matters is that he switched RX audio **on** — the state that triggered the fault — on all three and rebooted them, and the card stayed accessible. With RX audio off the fault cannot occur at all, which is why my own bench never showed it.

Audio and binaural CW remain a **declared beta**.

### Shipped in v1.16.10 — 2026-10-02

**Connecting the Tab5 no longer moves your radio to 160 m, and WSPR transmits in the cycle it was scheduled for.**

- ⭐ **The band scan puts the radio back where it found it** *(John W5JSS)*. On every CAT link-up the Tab5 reads your QMX's band list by walking the radio's own "Band config." menus — and leaving those menus drops the radio on 160 m, in whatever mode the menus left behind. It had done that to everyone, on every connection, since the band list existed. John's WSPR page was set to 20 m and his radio kept turning up on 1.837700 MHz in CW. I blamed his CAT link first and then his Virtual U3S beacon, and both were wrong; he disabled a beacon that was innocent, and it was his own beacon schedule that forced me to read the log properly. The frequency and mode are now saved before the scan and put back after it, and only if the scan actually moved them.
- ⭐ **WSPR transmits in its own cycle, and never in one the schedule forbids** *(John W5JSS)*. With more than one transmit cycle in a group, the first cycle of every group never went out: his beacon appeared at :02, :22 and :42 and never at :00. Worse, the burst it missed did not vanish — it slid into whatever cycle came next, and at the end of a group that is a **receive** cycle, so the beacon keyed off its own schedule and published that to wsprnet under his callsign. A spot landed at :16 against a schedule that only allows :00 and :02. The cause was that the transmission was armed from the receive loop, which arrives about one and a half seconds into every cycle — the previous capture ends exactly on the boundary and handing it to the decoder costs that long — while key-down has to happen within one second. No amount of reordering inside that loop could fix it, so the arming moved into a task of its own that waits on the clock and nothing else. On the bench it now arms **5 to 49 milliseconds** into the cycle instead of 1,437, both cycles of a group transmit, and the receive cycles stay silent.
- **The time sync no longer interrupts a transmission.** A WSPR or FT8 burst takes exclusive use of the CAT link for its whole duration. The QMX clock read, which runs every five minutes, could take that link over and then hand it back while the burst was still running — so for the last 80 seconds of a 110-second transmission the Tab5 was polling the radio 20 times a second while it was keyed. Nothing visibly broke, and it was wrong anyway. Ownership of the link is now counted rather than being a single flag that the last caller could clear.
- **The WSPR page says when the radio has left the page's band.** Set the page to 20 m, tune the radio to 40 m, and it now tells you rather than appearing to work.
- **The screenshot link opens in a tab again** *(John W5JSS)*. It had been changed to download a PNG, and he was right that the tab was faster. Timed against a real device: converting to PNG costs 62 milliseconds and the **download** costs 7.7 seconds, because the screen is sent uncompressed. Waiting for the whole thing before drawing anything left you looking at a blank tab for seven seconds; a plain link lets the browser paint it as it arrives. The PNG conversion is still there on "(save PNG)", where waiting is expected.
- **"Now turn on or reboot your QMX/+" waits until it is safe to obey** *(Dennis WN4FLA, Gyula HA3HZ)*. It appeared the instant the screen did, which is both too early to mean anything — the Tab5 is not listening yet — and actively harmful, because powering the radio on during start-up starves the Tab5 of memory for the rest of the session. The prompt now waits for start-up to finish and for WiFi to settle. It also no longer waits **forever** on a unit whose WiFi never connects, which is a fault I introduced earlier in this same cycle and caught by measuring rather than by anyone reporting it.
- **FT8: other stations' CQ calls can stay visible while you run your own CQ** *(Randy N4OPI)*. They were hidden for the whole of a CQ run so that replies to you are not buried, and that was not a setting — there was nothing to turn off, which is why Randy went looking through the filters and found nothing that explained it. There is now a **Show CQs in my run** filter, off by default, so nothing changes unless you want it. He wanted to spot an interesting station calling CQ during his listening slot and break off to work them, which seems exactly right.
- **The Tab5's TX tone panel updates while you watch it** *(Randy N4OPI)*. It drew the band occupancy when you opened it and then never again, so picking a clear slot meant closing and reopening it to see the current picture. The web version was right because the browser polls. It now repaints every second.
- **Switching RX audio on mid-session now tells you it needs a restart** *(Samuel W7STF)*. The audio hardware claims its memory at start-up, before the USB host takes that pool, so it is started at boot or not at all — turning audio on later genuinely cannot work. That was already true and correct; what was wrong is that the switch said nothing, so Samuel spent fifteen minutes wondering before rebooting. It now says so on screen.
- **A dead hosted WiFi link is recovered without a reboot** *(Bryan N0LUF)*. His WiFi dies and only a restart brings it back; his SD-card log shows the WiFi co-processor running further and further ahead and then going silent altogether. The Tab5 now checks the link every 30 seconds and, after six consecutive failures — about three minutes — power-cycles the co-processor and re-links, at most three times in a session before it stops and says a reboot is needed. ⚠ **This has never been seen to rescue a real wedge**: the fault exists only in Bryan's log and I have not been able to reproduce it here. The checking runs on every unit; the recovery has not run against the thing it is written for.

⚠ **Still unfixed and honestly stated:** audio still breaks up while a web page is open. **AM produces no audio** *(Samuel W7STF)* — the demodulator handles CW, USB and LSB only, so listening to an AM station means putting the radio in USB; I have looked at what AM needs and it is a small job rather than a large one, but it is not started. The WSPR waterfall shows nothing during the wait between cycles rather than a live view of the band, unlike WSJT-X *(Samuel W7STF)*.

Audio and binaural CW remain a **declared beta**.

### Shipped in v1.16.11 — 2026-10-03

**The WiFi link no longer dies when the co-processor hands over a full queue, and the microSD card can be ejected safely.**

- ⭐ **WiFi no longer dies on a busy network, and the cause was my own safety check** *(Randy N4OPI, Bryan N0LUF)*. The Tab5 talks to its WiFi co-processor over a four-wire bus, and when that chip has data waiting it says how much. I had put a guard in that path to refuse an impossibly large amount — a sensible-looking precaution. It was set at 24,576 bytes, and a genuinely full queue is 25,942. So every time the network got busy enough to fill the queue, the guard refused the read **and advanced the counter anyway**, as if the data had been taken. From that moment the Tab5 and the co-processor disagreed about how far through the stream they were, and they never recovered. The link was dead until a reboot. Reproduced here on the bench with a flood of traffic: before the fix the link died and stayed dead; after it, 2,029 of those full queues were handled with no deaths at all.
- ⭐ **The WiFi co-processor is no longer power-cycled over a reading that never happened.** The health check that decides a link is wedged could count a failed read as a bad answer rather than as no answer, so a unit that was perfectly healthy could have its WiFi chip restarted underneath it. It now only acts on a reply it actually received.
- **The microSD card is let go of before anything resets the Tab5.** A reset pulls the rug out from under the card mid-transaction, and the card keeps that confusion across the reset — there is no way to power it down separately, so it stays unreachable until the whole unit is powered off. That is why a card could take several attempts to mount after an update, or not come back at all. The Tab5 now releases the card first, on a firmware restart and ahead of an update.
- **Eject microSD and Restart the Tab5, in the settings drawer.** Eject puts the card down cleanly so you can pull it out without losing what was being written; it tells you when it is safe in a window you have to close, not a message that fades while you are looking at the card slot. Restart is a clean reboot from the screen instead of the power button.
- **The SD symbol follows the card, not the Tab5's patience.** It went grey when the Tab5 stopped retrying, which looked like the card had gone away when it had not.
- **Fixed a crash that could take the screen down about a minute after boot.** A new entry in the settings drawer was written one past the end of its list.

⚠ **SD Files on the web page is temporarily not working.** It shows an empty folder or says a file is missing, on a card that is fine. Your files are on the card and the Tab5 reads and writes them normally — only the web browser view is affected. Use the card in a PC until this is fixed.

⚠ **Still unfixed and honestly stated:** audio still breaks up while a web page is open. **AM produces no audio** *(Samuel W7STF)* — the demodulator handles CW, USB and LSB only, so listening to an AM station means putting the radio in USB. The WSPR waterfall shows nothing during the wait between cycles rather than a live view of the band, unlike WSJT-X *(Samuel W7STF)*.

Audio and binaural CW remain a **declared beta**.

### Shipped in v1.16.12 — 2026-10-07

**GPS time and date from a receiver on PORT.A or from a QMX+'s own GPS, and a check on the date before it is trusted.**

- ⭐ **A GPS receiver on the Tab5 itself, contributed by Eric (@ericmoritz)** *(#15)*. Plug an **M5Stack Unit GPS v1.1** into PORT.A, set **Settings -> Device -> Port mode** to *Unit GPS v1.1*, and the satellite gives you UTC **and the full date** with no internet, no radio and no question to answer. That last part is what makes it worth having: every other offline source on this device gives a time of day only, so the day itself was always a guess. Eric wrote and tested the driver; I merged it, moved its stack into external memory, moved the work onto the second core, and un-routed the transmit pin so the receiver cannot be talked to by accident. A GPS symbol at the right-hand end of the bottom bar shows what the receiver is doing — amber while acquiring, green when locked, red when a lock has gone stale.
- ⭐ **A QMX+ with its own GPS now hands over the date as well as the time.** On radio firmware 1.04_004 and later the Tab5 asks the GPS receiver directly instead of reading the radio's clock, and that answer carries the date. So an offline QMX+ with a sky view also answers the date question by itself. This also settles whether your radio has a GPS at all from the radio's own answer, rather than inferring it from a clock that agrees with ours — which never worked offline and could be fooled by a clock we had set ourselves.
- ⭐ **The Tab5 no longer sets the clock of a radio that has its own GPS** *(#174)*. If the Tab5 could not prove a radio was GPS-disciplined it pushed its own time in to set the radio's clock. On a radio that already had GPS that push left the clock about a second slow, which is exactly the disagreement the GPS test looks for — so the next test failed too, and the radio was pushed again. The only way out was a power cycle of the radio. The Tab5 now asks the radio whether it has a GPS fitted before deciding to set its clock.
- ⭐ **Three faults in the date check, all reported by royord** *(#18)*. The supercap clock reporting itself as valid was being taken as the date being right — it is not; it only means the battery never went flat, and another firmware writing that clock leaves no trace. royord flashed the M5 demo (which sets 1901), came back to this firmware, and the panadapter was certain about a date over a century out. The clock is now believed only when our own record backs it up, has not gone backwards, and is not so old that nobody has been watching. Second, the question closed itself the moment WiFi arrived **even when you had opened it deliberately** to change the date, which made it impossible to set a date by hand on a unit with working WiFi. Third, both clock windows drew their text underneath their own buttons.
- **SD Files on the web page works again.** The previous release shipped with this listed as broken. The card was never the problem: a file is read in large blocks and the memory those reads need has to be of a particular kind, so a read that could not get it came back short — and the browser was handed a truncated file as though it were whole. Reads no longer need that memory per block, and a short read is now an error instead of a silent half-file.
- **The waterfall is smoother, and you can set how fast it scrolls in rows per second.** The band-plan strip along the spectrum was being redrawn 6.7 times a second to produce an identical picture, which was 20% of all the drawing work the Tab5 did; it now draws when something changes. The drawer's **Rate** control is in rows per second (1 to 40) instead of a 1–4× multiplier, so you can go slower than the old floor of 10.
- **The web waterfall no longer stalls for a second at a time** — it was stopped 4.2% of the time, and by my own code pausing the stream rather than by the network.
- **Three settings the browser saved but never applied**: TX tone hold, CW pitch and CW calibration. The page said Saved, the value went into storage, and the running firmware carried on with the old one until the next restart. A CQ run kept transmitting onto a tone that the same firmware had just reported as occupied by ten stations.
- **The web page no longer offers bands your radio does not have** *(Brian WA6JFK)*. Picking 6 m, 10 m or 12 m from the browser tuned his QMX nowhere near the band. Every screen on the Tab5 already filtered its buttons against the radio's own band list; the web server served a fixed table instead.
- **FT8 decoding is about twice as fast on a busy band.** Two separate pieces of wasted work: a second-chance decode pass that ran on every candidate that had already failed and, measured over 35 reference recordings, recovered **not one decode** in 494 ms of extra work; and candidates that will never decode burning all 30 of their error-correction rounds instead of being abandoned when they stop improving.
- **FT8 answers a caller faster when you are running CQ**, not only when you are calling someone — the step that puts your partner's signal at the front of the queue was switched on for one of those and not the other.
- **Long messages on screen are no longer cut off** *(Samuel W7STF)*, and the warning that switching RX audio on needs a restart is now a window you have to dismiss rather than a message that fades after twelve seconds. Samuel lost fifteen minutes to that message the first time around, which a notice you can miss does not fix.
- **The User Guide PDF button on the website was a 404.**
- **The QMX has no FM, and the documentation said it did.**
- ⚠ **A Module GPS v2.1 on the 30-pin bus is supported in the code and has never been run on hardware.** It is the same receiver as the Unit GPS and the only difference is which pin it arrives on, but nothing about it is verified and there is no control for it on screen — it is switched on over the API only (`{"action":"gnss_mbus","on":true}`). Treat it as untested. The Unit GPS on PORT.A is the one that has been used.

⚠ **Still unfixed and honestly stated:** the waterfall blanks for a single frame each time it scrolls a row, which reads as a flicker *(Bryan N0LUF)* — the panel is reading the same picture the Tab5 is drawing into, and the real fix is a second buffer, which is not a small change. Audio still breaks up while a web page is open. **AM produces no audio** *(Samuel W7STF)* — the demodulator handles CW, USB and LSB only. The WSPR waterfall shows nothing during the wait between cycles rather than a live view of the band, unlike WSJT-X *(Samuel W7STF)*.

Audio and binaural CW remain a **declared beta**.

### Shipped in v1.17.0 — 2026-10-10

**JS8 Normal arrives: the Tab5 decodes JS8 off air and can send free text back, with a conversation page of its own. A GPS Stats page with a live sky view. And the 3.5 mm jack can now be the receive source instead of the radio's USB.**

- ⭐⭐ **JS8 Normal — receive.** JS8 joins FT8 and FT4 in the preset picker, and the Tab5 decodes it on its own: sync, LDPC error correction and the CRC check, all on the device. Proven on air against real stations, including other people's free text arriving intact (`F6HCM: SQUARESDR2, 20W, EF ANTENNA 10/(15/)20`). Directed messages and heartbeats are read and shown with the sender's callsign and grid.
- ⭐⭐ **JS8 Normal — transmit free text.** Type a message, see what it will cost, and send it. There is a **Free text** button under Call CQ on the Tab5 and a composer under the conversation on the web page. Before anything is keyed both tell you how many frames the message takes and how many seconds it holds the frequency, and show the text exactly as it will go out — upper-cased, spaces collapsed, anything unsendable dropped. A twelve-frame message is three minutes of transmitting and is not something to find out afterwards. A real JS8Call at the other end reassembled a three-frame message of mine and showed it complete, with the end-of-message marker it draws for a finished transmission. A CQ from the Tab5 was decoded by a second station.
- ⭐ **A JS8 page.** Stations and Conversation as two tabs: who is on the band, and what has been said. Rows are tappable, and the same page is in the browser.
- ⭐ **GPS Stats.** A page of its own under Radio in the drawer, and on the web. It draws a live sky view — the satellites in use, elevation rings and the compass axes — alongside the fix, the satellite count and which receiver is answering. The clock itself now says whether time came from a GPS on the Tab5 or from the radio.
- ⭐ **Your grid, filled in from the fix.** If the GPS has a position, the station grid fills itself. It will never undo a correction you typed by hand.
- ⭐ **Both GPS receivers now work, and both are confirmed on hardware.** The **Unit GPS v1.1** on PORT.A — contributed by Eric (@ericmoritz) — gives you UTC and the full date offline: plug it in and set **Port mode (relay / Unit GPS)** in the drawer to *Unit GPS v1.1*. And the **Module GPS v2.1** on the 30-pin M-Bus is now actually running rather than supported on paper, which is what v1.16.12 had to say about it. For that one it is **DIP switch 6** — the silkscreen group reads backwards until you realise it is named from the host's side, not the module's. Either receiver drives the clock, the date and the sky view below.
- ⭐ **CW keyer speed, from the browser and the Tab5** *(Ralph Hellmig)*. A slider in the drawer above IF calibration, and the same control on the web page. It sets the speed over CAT and reads back what the radio actually took, because the radio is the authority and does not store it.
- ⭐ **The 3.5 mm jack as a receive source — declared beta** *(Tony, @tony1tf, #17)*. Tony asked for an audio input for digital modes, and then ran a test build on his own Tab5 to find out where the jack actually lands — the mic ring arrives on the audio chip's third channel, which is the fact the whole feature is built on. An input selector lets you feed the panadapter from the headphone jack instead of the radio's USB audio, with a level meter, a clip indicator and the jack wiring drawn on screen. The signal path is real and measured, built around a 255-tap filter that a test harness caught me getting 33 dB wrong at 300 Hz before any of it ran. ⚠ **No signal has been decoded through it yet.** The path runs, the samples flow and the levels read correctly with nothing plugged in; that is as far as it is proven. In this mode the USB radio connection is off by design.
- **Tap and hold a frequency preset** to highlight it, slide to the one you want, and release to tune. No more mis-taps on a moving train.
- **+6% more decodes**, by opening the top end of the waterfall the decoder searches. Signal reports are also recalibrated against the reference decoder `jt9`, from 154 paired decodes rather than a guess.
- **One transmission is one line in the list again.** A single station's call could appear up to 23 times in one slot. The decoder now recognises the same message found at several frequencies as one message.
- **The S-meter read a whole S-unit high below S9**, and the browser was right all along. Fixed on the glass.
- **"DT" meant two different things under one heading** *(Randy N4OPI)* — the Tab5 and the browser showed different numbers for it. They now agree, and it stays blank until at least two separate stations have been heard, because one station cannot tell you whether your clock or theirs is off. **The browser also gained a second column, `DTR`**, which is the raw slot-boundary-relative offset — uncorrected, and carrying about 0.5 s of receive audio latency, so it is not comparable with WSJT-X's DT. It is the number that moves when a transmitter's timing moves, which is what you want when checking your own TX. Both columns sort on the raw value, and hovering either heading explains which is which.
- **The battery percentage was wrong in two ways.** A charge limit of 80% put "85% (limit)" on the bar, and the percentage truncated so 79.59% read as 79. Both fixed against a measured internal resistance on two packs rather than a guessed one. A failed battery-chip read also counted as a flat pack and restarted charging.
- **A GPS-equipped Tab5 no longer writes its settings once a second.** The Unit GPS was committing to flash and setting the clock every single second — 86,400 times a day.
- **More room inside the firmware.** 47 KB moved out of the scarce internal memory, and seven task stacks that were sized on measurements taken before their deepest code had ever run — two of them 87% and 91% full — given proper margins. None of this is visible; all of it is the difference between a unit that stays up and one that does not.
- **In the browser, to match the Tab5:** the RX audio settings, the dB-range presets, the JS8 conversation pane, and update downloads that continue in the background.

⚠ **JS8 is new, and I am calling it a beta.** Receiving is proven on air. Sending free text is proven on air. A full automatic two-way JS8 QSO has **not** been completed yet — that is the next piece of work. Compound callsigns are not handled.

⚠ **Still unfixed and honestly stated:** the waterfall blanks for a single frame each time it scrolls a row, which reads as a flicker *(Bryan N0LUF)* — the real fix is a second frame buffer, which is not a small change. **AM produces no audio** *(Samuel W7STF)*. The WSPR waterfall shows nothing during the wait between cycles, unlike WSJT-X *(Samuel W7STF)*.

⚠ **If you are upgrading from v1.16.11 or older**, your waterfall rate will read 10 rows/s once, because v1.16.12 changed how that setting is stored. Set it again and it stays.

⛔ **The licence changed from MIT to GPL-3** on 2026-10-09. Nothing about using or flashing this firmware changes. The obligation falls on anyone **distributing a modified build**, who must publish their source. The reason was JS8: the coding tables it needs exist only inside JS8Call, which is GPL-3, and a permissive licence put them out of reach.

### Shipped in v1.17.1 — 2026-10-11

**The web page stopped reading the radio's status in v1.17.0. This fixes it, and fills in the documentation JS8 should have had when it shipped.**

- ⛔ **The web page showed no band, no mode and no bandwidth, and never followed the Tab5** *(Randy N4OPI)*. On v1.17.0 the status poll threw an error on every single tick, so everything it paints was left at whatever it had — the band, mode and bandwidth fields stuck at `--`, the page stuck on the panadapter whatever the Tab5 was doing, and the Pause state never updating. The spectrum and waterfall kept running because they arrive over a separate connection, which is exactly why it looked alive but stuck. A reload did not help and nor did rebooting the Tab5, because the fault was in the page. One wrong variable name, in a line added for the JS8 composer.
- **A page that stops reading status now says so.** Three failures in a row put a banner across the top naming the error. The same kind of fault hid in the browser console once before and shipped again; the console is not where anyone looks while the page still looks healthy.
- ⭐ **JS8 is in the documentation now, where it should have been.** It was a chapter nobody was pointed at: the front page of the manual and the website both still described an FT8/FT4 station, the feature lists did not mention JS8, the table of contents left it out, and Quick Start Step 8 described one mode. JS8 now sits beside FT8 and FT4 everywhere — what the mode is, that it is a sub-mode of the same page and how you reach it, the Conversation tab, the Free text button and the composer.
- **Eleven terms readers meet in the guide were not in the glossary**, including **DT**, which appears on eleven pages and had never been defined, and **OTA**, which appears on fifteen. JS8, free text, heartbeat, directed message, GNSS, NMEA, pileup and slot are defined too, and the FT8/FT4, GFSK and LDPC entries were out of date.
- **The User Guide PDF now has a Troubleshooting chapter.** The website and the manual inside the firmware both had one; the printable guide — the copy you take somewhere with no internet — did not.
- **Receive from the 3.5 mm jack was missing from the README entirely**, so it never reached the PDF either. It is written up now, with the beta warning it carries, and Tony is credited for it: he asked for the feature and then ran a test build on his own Tab5 to find where the jack lands, which is the measurement the whole thing rests on.
- **GPS Stats and CW keyer speed** were likewise absent from the README and the PDF. Both are now described where the rest of the features are.

⚠ **Everything in v1.17.0 still stands**, including that JS8 is a beta and that nothing has yet been decoded through the 3.5 mm jack.

### Shipped in v1.18.0 — 2026-10-12

**Your radio can now be told a PA voltage it must never exceed, and the Output power control has stopped inventing one.**

- ⭐ **"Never exceed PA voltage"**, a new setting in the Output power section of the drawer. Set it and Calibrate Power's sweep stops there, and the window tells you how many steps it will key before you start. It is off by default, so nothing changes until you set one. This is the only PA-voltage setting that nothing but you writes — Declared power, Output power and WSPR all write the radio's own *Max. PA voltage*, which is exactly why that one cannot be used as a limit. Use it for a 9 V build, a radio with a known weakness in the finals, or any PA you do not want driven to 12 V. Proven on hardware: a sweep into a dummy load with the limit at 11.5 V ran 43 of the 45 steps and put the radio back where it started.

- ⛔ **Opening the drawer could change your Max. PA voltage, and store the change** *(Bryan N0LUF)*. Bryan ran Calibrate Power and found his Max. PA voltage had gone from 11.5 V to 12. The sweep was not at fault — it reads the voltage, restores it and confirms that by read-back. What overwrote it was the **Output power** control on the next drawer open: calibration deliberately sets no target of its own, so that control found nothing stored, picked a calibrated step anyway, sent it to the radio and then saved it as Bryan's own per-band setting, where it survived a reboot. A control with nothing stored now displays and sends nothing. ⚠ An earlier fix for the same code changed which wrong value was sent instead of stopping it being sent at all, which is why this came back with a different number in it.

- **Calibrate Power promised 45 steps when it was going to run 43.** The dummy-load warning was written once when the window was built and never looked at your limit. The step count is what you use to judge whether you have time for the sweep, and the minutes scale with it, so both now follow the limit.

- ⭐ **Portable and special-event stations were invisible in JS8, and now they are not.** `G0ABC/P`, `W1ABC/4` and special-event calls travel in a frame that needs a different codec, and until now the Tab5 refused that frame rather than risk putting somebody else's callsign on your screen. It reads them now, and that is **proven on air**: `SV2BBO/A` was decoded twice on 20 m and entered the station list under its full callsign. Three of the 52 JS8 decodes in that three-hour listen were frames of this kind, so it was not a rare corner — it was a steady trickle of stations you could not see. The same work found that a compound callsign in a *transmitted* CQ could have gone out one character short, which is a different station; that cannot happen now.

- **The saved diagnostic log was quietly throwing away history.** `qmx-log-saved.txt` is the copy that survives a power-off, and it was set to hold two generations of 256 KB on a partition of 934 KB. SPIFFS cannot reclaim space without a whole free block to work in, so it ran out long before reaching that size and dropped a whole generation each time, a few hundred times over. What you actually got was smaller than the 512 KB it was aiming at, and unpredictable. It now holds 256 KB that it keeps. On the same partition, the boot-time repair that is supposed to tidy a damaged filesystem could never write its repair down while the partition was full, so it reported the same fault at every boot for weeks and fixed it never; it now runs after the space is freed rather than before.

- **Your PA-voltage limit now survives a backup.** It was missing from `GET /api/config`, so restoring a backup silently put you back to no limit — on the one setting that exists to protect the radio.

- ⭐ **The manual had become two manuals, and the printed guide was printing both.** The README and the guide pages had drifted into separate accounts of the same features, and the PDF builder pulled from both into the same chapter — about an eighth of the printed guide was a stale copy of itself. Receive-from-the-jack and the web API had no chapter at all. The checker that is supposed to catch this had four blind spots and was reporting clean. All fixed, and the checker now also refuses a document that names a source file which does not exist — which is how `util/fps.c`, a file that has never existed, sat in the project layout, and how both trees came to describe a 10 Hz task as running at 30.

⚠ **If you have set "Never exceed PA voltage"**, remember it caps the calibration sweep too. A band calibrated under a limit only describes the radio up to that limit, so raise it and recalibrate if you later want the full curve.

⛔ **A correction to what v1.17.0 told you about JS8, because it was misleading.** That release said "a full automatic two-way JS8 QSO has not been completed yet". That was true in the sense I meant it — I had not proven a complete exchange on air — but it reads as though the automatic exchange is not implemented, and it is. If you have automatic replies switched on, **your Tab5 answers JS8 callers with a signal report by itself**, and has done since v1.17.0. Gyula HA3HZ found this in his own log, with four stations answered unattended, after I had told him it was not possible. Nothing is broken and nothing has changed in this release — but if you did not know your station was answering on its own, now you do, and the automatic-reply setting is where you turn it off.

⚠ **Everything said about JS8 in v1.17.0 still stands**: it is a beta, a full automatic two-way QSO has not been completed, and nothing has yet been decoded through the 3.5 mm jack.

### Shipped in v1.19.0 — 2026-10-15

**AM is demodulated on the Tab5 itself, and the SWR limit now stops a WSPR burst the way it has always stopped an FT8 one.**

- ⭐⭐ **AM, on the Tab5, from the I/Q** *(Samuel W7STF)*. Put the radio in AM and you hear it. The demodulator runs on the Tab5 from the raw I/Q the radio already sends, which is why the bandwidth is yours rather than the radio's: the QMX's own AM filter is fixed at 3.2 kHz and sits in its audio, not in the I/Q path. Tap **BW** in the top bar while in AM and choose **4.0, 6.0, 8.0 or 9.6 kHz**. 6.0 is the default. **Proven on air** on a broadcast station at 7.260 MHz. Until now AM was silent and an AM station meant listening to it in USB.

- **Why 6.0 kHz and not the widest.** A shortwave broadcaster transmits about 4.5 kHz of audio, so 9.6 kHz carries the whole thing — but the channels are spaced only 5 kHz apart, and at 9.6 the filter edge sits about 45 Hz from the next station's carrier. On a quiet channel take 9.6 and hear the station in full; on a crowded evening 6.0 is the one that keeps the neighbour out. Your choice is remembered.

- ⭐ **Your SWR limit now protects a WSPR transmission** *(Bryan N0LUF)*. Bryan's radio transmitted all night after his Tab5 restarted mid-burst, and looking into it showed that the SWR limit did nothing at all in WSPR — it cut an FT8 or FT4 burst, while WSPR measured the figure, wrote it in the log and carried on. His antenna reaches 5.1:1 in the rain. WSPR now samples through the burst and stops it where it stands, and refuses to arm the next one until you clear the latch. **Proven on air**: 2.4:1 against a 2.0:1 limit cut a transmission after 11 seconds instead of 110. ⚠ The WSPR chapter has promised this for some time; the firmware did not do it.

- **One limit, one latch, whatever the mode.** A bad antenna is a fact about your station and not about the mode you were using, so a trip in WSPR stops FT8 as well and the other way round.

- **The panadapter now asserts receive when it reconnects to the radio.** If the Tab5 restarted while the radio was keyed, it reconnected and left it keyed. ⚠ This would not have saved Bryan — his radio's USB had already locked up, so nothing sent could reach it — and nothing on the Tab5 can guarantee the radio stops when the Tab5 is what died. Your radio's own `CAT config → Timeout` is the protection for that case; it is enabled by default at 120 seconds, and it has to be off if you use VOX.

- ⛔ **The browser acted on the WSPR page's top bar while the Tab5 refused to** *(John W5JSS)*. On the Tab5, Band, Mode, BW and Zoom are greyed out on the WSPR page because that page owns the dial. The web page drew them grey and then acted on them anyway. Picking 20 m from the browser wrote the FT8 frequency to the radio while WSPR carried on labelling its spots 160 m — so John saw no spots, a mismatch warning he had to find on the glass, and his own signal reported on a band he was not on. Four of the six things he reported were this one defect. The browser now refuses those four controls there, with a reason, exactly as the Tab5 does. Freq stays live on purpose, so a beacon off the standard dial can still be chased.

- ⭐ **JS8 Slow, Fast and Turbo are selectable**, from the **JS8 speed** row in the drawer and from the JS8 tab in the browser. ⚠ **Only Normal is proven on air** — the others are built and they transmit, but no contact has been made on any of them. Turbo was thought to be out of reach over the control link; the tone command measures about 250 microseconds, so the Tab5's side of it is fast enough. The radio's side is not measured.

- **A tap on a JS8 station now selects it** *(Ryan KK6DZB)*, who held a real JS8 QSO on the Tab5 and sent a full UI draft back. Tapping a row selects that station; the SNR and GRID buttons send to it; free text opens with the pair of callsigns already in place; a CQ is sent once rather than repeating. Three smaller things from the same work: the conversation filter worked on the glass and not in the browser, the target chip truncated a station to "tap a stat...", and the "free text sent" line was overwritten within a second of appearing.

- **A finished FT8 QSO held the radio for a whole extra cycle** *(Bruce N9JCV)*. The check that closes a completed exchange ran once per slot, so a QSO that finished early stayed busy until the next slot boundary. It now closes when the final transmission leaves the air — measured at 19 milliseconds on a real contact.

- **The version in the firmware could be a release behind.** The version string was baked in when the project was last configured rather than when it was built, so a binary could report a release it was not. If you ever compared the version on your screen against what you flashed and they disagreed, that is why.

- **Every path that can key the radio is now written down and checked** — eleven places that can arm a transmission, six of which can do it unattended, verified against the code by a tool that runs every release. This exists because v1.18.0 went out without my knowing my own release answered JS8 callers by itself, and a user had to tell me.

### Shipped in v1.20.0 — 2026-10-15

**You can listen to the radio in your browser, and AM reaches broadcast widths.**

- ⭐⭐ **Listen to the receiver in the browser** *(Samuel W7STF, asked 2026-07-15)*. Click the **▶** button at the top right of the web page, immediately right of **F**, and you hear the radio through your computer or your phone. What is streamed is the Tab5's own demodulated audio, tapped after the filter and the AGC, so the browser and the speaker cannot disagree about what the radio is doing. It works even on a Tab5 that booted with its speaker off.

- **The speaker and the browser are exclusive, deliberately.** A browser listener mutes the Tab5's speaker and hands the audio back when it stops or the page closes. Audio in two places at once is not something I wanted to build, and one listener at a time is what the design says.

- **Hover the ■ button and it tells you how the stream is doing** — frame gaps, re-primes, and chunks dropped to clock drift. On a quiet network all three stay at zero. CW, CW-R, USB, LSB and AM produce audio; in any other mode the button lights and nothing arrives, and the tooltip says so.

- **The card was interrupting the audio, not the network.** Browser audio broke up about twice a minute, and the cause was the 30-second write that mirrors the diagnostic log to the SD card: measured at 150–700 ms per tick and once at 4.8 s, long enough to run the player dry. That tick is now held off while anybody is listening, and the backlog waits in RAM, which is what the RAM ring is for. The cost, stated plainly: a crash while you are listening loses the tail of the diagnostic log.

- ⭐ **AM reaches 10.0 kHz and 20.0 kHz.** The AM list already spanned 2.0 to 9.6 kHz; the two widest settings needed the decimator run at half the rate, which costs a whole core, so the rate now follows the **width** you chose rather than the mode. Below 4.8 kHz of half-bandwidth nothing changed.

- ⚠ **The QMX has no AM bandwidth of its own to match.** Its firmware reports a fixed 3200 Hz in every mode but CW, and the eight selectable filter widths are CW-only. The Tab5's own AM filter therefore both exceeds and undercuts anything the radio offers, and the widths above are the only ones that matter.

- ⛔ **Every FT8 action button disabled itself the moment you hovered it** *(Randy N4OPI and Ryan KK6DZB, same day)*. A v1.19.0 regression: the rule that locks the dial on the WSPR page had been pasted into the list of hover selectors, so hovering any FT8 button greyed it out. Fixed, and the web checker now refuses that shape.

- **The CW decode strip is four rows**, and the row count is one number rather than two that could disagree.

- **JS8 speed is pickable on the JS8 screen itself**, not just in the drawer, and a non-Normal submode now says which one it is on the glass. ⛔ A JS8 submode other than Normal decodes nothing and survives a power cycle, so a radio left on Fast or Turbo looks like a dead receiver — the label is there to stop exactly that.

- **The JS8 transmit pane prints the words going out**, not "frame 3 of 7", and the frame counter stops counting when the run ends. The JS8 page no longer offers what it cannot do and names what it is.

- **A Flush button in the web UI**, and JS8 lines that are addressed to you are marked as such.

- **The SelfSpotter screen says why the feeds are empty** when receive audio is holding them off, instead of showing nothing and explaining nothing.


---

### Shipped in v1.20.1 — 2026-10-18

**A patch release. Nine field reports from one week, fixed — and the Tab5 can now be powered off from the drawer and from the browser.**

- ⭐ **Power off the Tab5, from either screen** *(Randy N4OPI)*. Randy's QMX+ is headless and runs from 18650s inside the radio; when the radio shuts itself off on low volts the Tab5 keeps draining the same pack, and he has already lost a set to undervoltage. There is now a **Power off the Tab5** button in the settings drawer, directly under Restart, and the same control in the browser's Miscellaneous section. Both ask twice. It is a real shutdown, not a sleep: the radio is put back into receive **first**, so a transmission in progress cannot be left keyed, and settings are flushed before the power goes. I measured that it stays off with 5 V still present on the USB-C input, which is Randy's exact setup. The drawer button is in the **Advanced** section.
- ⛔ **The CAT pause banner was sitting on the QMX's own menu header** *(Bryan N0LUF)*. Going to **Radio menus** and then **System Config** on a QMX+, Bryan's TCXO frequency changed by itself when he moved off the setting, and twice he had to factory-reset the radio to get serial access back. The pause banner was drawn over the terminal's header. Fixed.
- **The final re-send could only ever send "73", never RR73** *(Don WB0LQW)*. Don's RR73 was missed, his partner properly repeated the signal report, and the machine did not put the RR73 back on the air — it sent a plain 73 instead. The tracker was reading a flag that is always cleared by the time it is read.
- **"Exclude stations worked before" excluded nothing** *(Randy N4OPI)*. The box worked; the label was wrong, and wrong in the way that matters — it sat among filters that really do hide rows, so there was only one thing it could be read to mean. It gates who the machine calls automatically, and it is now labelled for that. Whether it should also hide the rows is a separate question and Randy's original request is still open.
- **A station already worked showed as new, once the log passed about 1000 QSOs** *(Gyula HA3HZ)*. The worked-call cache held a fixed 1024 entries and its overflow did nothing at all — no log line, nothing on screen. Once it filled at boot, every new contact went to the file and never to the cache, so the decode row stayed green for a station just worked and "Never auto-call worked-before" stopped filtering it. Gyula found it by deleting his log and watching it come right.
- **The browser's Listen button could spend its click before the audio existed** *(Bryan N0LUF)*. On Firefox the audio context was created after a round trip to the Tab5, and by then the browser no longer counted it as started by your click. Chrome forgave this and Firefox did not. ⚠ Bryan's silence was not reproduced here, so this is a candidate for his report rather than a proven cause — fixed because it is wrong either way.
- **The web listen diagnostics could not show a stall** *(Samuel W7STF)*. Hovering the Listen button reports frame gaps, re-primes and chunks dropped to clock drift. Samuel heard the audio stall and speed up while all three numbers sat still. They now repaint when any of them moves.
- **FT8 on the 3.5 mm jack never decoded anything** *(Tony, @tony1tf, #19)*. Audio into the jack, spectrum on the glass, WSPR decoding off that same input — and FT8 silent at every local-oscillator placement. The FT8 slot loop waited for the radio's CAT connection before it would start, and in line-in mode there is no radio to wait for, by design. It waited for something that cannot happen. WSPR has no such gate, which is why WSPR worked.
- **Line-in no longer pretends it has a dial** *(Tony, @tony1tf, #19)*. Tony picked 80m and said it should be showing audio frequencies. He was right, and half the screen already agreed with him: the axis was in audio Hz while the top bar read 80m with a band-plan strip of CW and SSB segments under an audio spectrum, with no radio attached. It now says **Line-in mode** and nothing else.
- **The decoded-CW pane gets a Clear button, and a 2-or-4-line choice** *(Bryan N0LUF)*. With enough wrapped text it got hard to find the boundary between fresh and old decode. A click inside the pane still tunes the radio — that is deliberate, the waterfall underneath stays click-to-tune — so Clear is its own button.
- **AM widths above 6.0 kHz are withdrawn** *(Samuel W7STF, and my own measurements)*. 8.0, 9.6, 10.0 and 20.0 kHz are gone from both screens; the list now stops at 6.0 kHz. **Two different reasons, and they are worth separating.** **10.0 and 20.0 kHz** needed the decimator run at half rate, and measured on the bench that pins a processor core with no idle left at all and the audio stutters — Samuel had already said the 20 kHz filter should go. **8.0 and 9.6 kHz cost nothing extra**: matched 60-second windows measured AM at 4.0 and at 6.0 kHz at the same processor load, so width is free up to that point and those two would have been free as well. They are withdrawn because they were never run end to end — they entered the list on a filter measurement and a listening report, and nothing since has confirmed them. I would rather offer only the widths I have actually measured.
- **RX audio's enable and volume are now on the web API too.** Every knob around them was already there — gain, pan, AGC, AM bandwidth, headphone mute — but not the switch that decides whether any of them run. **And enabling RX audio needs a restart**, which until now was said only in the serial log: the box ticked, stayed ticked, and nothing played. The Tab5 now tells you. The restart itself is unavoidable — the audio codec is opened at boot, before the USB host claims the memory it needs.
- **FT8 pile-up handling** *(Randy N4OPI)*. Randy reported the machine working the first caller and the next, then returning to CQ even with a highlighted caller still calling. The slot loop advanced early the moment a decode addressed to us appeared, and the pile-up capture then saw only the decodes published up to that instant rather than the whole slot. That is fixed, and the diagnostic log now says what the pile-up held and why a candidate was passed over, which it never did before — an empty list, a short one and one where everybody was refused all printed nothing. ⚠ **Not yet confirmed on air.** It needs a live pile-up to exercise and I have not had one since the change.
- **Documentation.** The browser's **DTR** column is now described — it shipped in v1.17.0 with nothing anywhere explaining it, while Randy was asked to report on it. DT is corrected against the band consensus and matches WSJT-X; DTR is the raw offset and is the number that moves when a transmitter's timing moves. The **DT** column's own entry also now says that it reads `--` until two separate stations have been heard. And the audio guide opens with **"Getting audio — start here if you hear nothing"**: mode first, because FT8, FT4, JS8 and WSPR all run in DiGi and DiGi produces no audio by design; then the restart that enabling RX audio needs; then the browser's play button, which two people reported as broken audio when the stream was working and the button had never been pressed; then which of the three volume controls acts where.

⚠ **Everything v1.20.0 said still stands.** This release adds no new features beyond the power-off button.

### Shipped in v1.20.2 — 2026-10-20

**A patch release. Everything reported in the two days after v1.20.1, one thing v1.20.1 shipped broken, and a correction that matters to anybody who uploads WSPR spots.**

- ⛔ **WSPR spots were uploaded to wsprnet on the wrong frequency, if you changed band from the browser** *(found while fixing John W5JSS's report)*. The browser's WSPR band change wrote the page's dial figure but never retuned the radio, so the page and the radio disagreed — and every spot decoded after that went to wsprnet under the frequency the page was showing, not the one you were listening on. John's own log caught it: *"dial MISMATCH: the radio is tuned to 21.094600 MHz but this page is set to 14.095600 MHz"*. **This is data already in a public database, under your own callsign, with nothing to mark it wrong.** If you have changed WSPR band from the browser on v1.20.0 or v1.20.1, treat those spots as suspect. Changing band on the Tab5 itself was never affected. Fixed.
- **WSPR received nothing at all if you came to the page from FT8** *(John W5JSS)*. The receiver needs two large buffers; FT8 had not finished handing its memory back, and the wait gave up 1.8 seconds too early. Every candidate was then rejected and the diagnostic log filled with allocation failures — which reads exactly like a dead band and is not one. The wait now watches for FT8 actually letting go rather than counting seconds, and the same mistake in the other direction is fixed too.
- **The power you set was not the power transmitted, from the browser** *(John W5JSS)*. A burst at 2 W with Settings declaring 1 W.
- ⛔ **The AM bandwidth popup had two bad rows** — v1.20.1 only. The 10-17 width trim cut the list to four entries and left the count at six, so two rows were built from whatever happened to follow the list in memory, and tapping one applied a nonsense width. The count is now taken from the list itself and the build refuses them if they ever disagree again.
- **AM 8.0 and 9.6 kHz are back** *(Kevin KQ4DTX, Samuel W7STF)*. I withdrew them in v1.20.1 because they had never been run end to end. Kevin uses 9.6 kHz daily and Samuel asked for 8.0 kHz back, which is the evidence I said was missing. Measured, those two widths cost nothing over 6.0 kHz.
- **Settings would not save with no QMX attached** *(Randy N4OPI)*. The Settings page sends every field on every Save, and one of them — the CW keyer speed — goes straight to the radio rather than being stored here. With no radio to send it to, the whole save was refused with "Save Failed (HTTP 400)", and part of it had already been stored anyway. Now anything the device cannot carry out is reported beside a successful save: *"Saved — CW keyer speed was not sent, no CAT link to the radio"*. A refusal now means nothing at all was stored.
- ⛔ **A Tab5 that cannot save anything now says so** *(Sergei AA1SL)*. Sergei's unit received stations perfectly, forgot every setting, and refused to transmit — which is one fault, not three: with no callsign stored, every transmit path refuses. The firmware knew, and said so only on the serial console. It now says it on the screen at start-up, in the browser as a banner, and on the Save button itself. **The usual cause is installing with the M5Launcher**, whose partition layout has no room for the panadapter's settings; the cure is the project flasher with **E** at the prompt, which rewrites the partition table. The documentation now warns about this in three places.
- **WiFi ignored the Preferred network on the first boot after an update** *(Randy N4OPI)*. *"A restart of the Tab5 with nothing else touched restarts, honoring the Preferred Network setting."* The preference was being abandoned rather than ignored, on all three paths that set it, and the retry budget was being spent before it got its turn.
- **Web audio went silent after a disconnect** *(Samuel W7STF)*. *"If the web-UI cannot support audio for hours on end without disconnects, that is unfortunate."* It now carries through a reconnect by itself. Measured here: audio returned 16 seconds after the link came back with nobody touching the browser.
- **The spot map now centres on your own station** *(BD4AHS)*, rather than merely including it. Fit is still Fit; centring is its own entry.
- **Stations you have worked before can be hidden, not just greyed** *(Randy N4OPI)*. This is Randy's original request from the "Exclude stations worked before" confusion in v1.20.1, and it is a **separate** switch: "Never auto-call worked-before" still decides who the machine calls, and the new "Hide worked-before" decides whether the rows appear at all. Off by default, so nothing changes unless you ask. Per band, on both screens.
- **Re-send stays available until your final is acknowledged** *(Don WB0LQW)*. Don's RR73 was missed and the controls vanished the instant it was sent — the one window where the contact could still be saved was the one window with no buttons in it. The row now stays up for the five minutes the machine itself keeps watching, Re-send puts that same final back on the air, and Cancel ends it. On the Tab5 as well as in the browser.
- **Transmitted morse is drawn in its own colour** *(Samuel W7STF)*, on both screens. The radio already tells us which characters are ours; it was being discarded.
- **JS8: a station asking for a signal report with the `SNR?` command is no longer ignored** *(Gyula HA3HZ)*. The report exchange was always automated, but the explicit command was read by nothing, so anyone using it got silence. The Tab5 and the browser now say who is asking, and one press of SNR answers them. **It does not answer by itself** — that would be the radio transmitting with nobody deciding to, and it stays a deliberate press.
- **A BAND column in the browser's WSPR list** *(Kevin KQ4DTX)*. The Tab5 had it and the browser did not. It matters most with band hopping on, where every spot sits inside the same 200 Hz window.
- **The browser's Listen button says "Listen"** *(Bryan N0LUF, Randy N4OPI)*. Two people never found it, one of them after reading the manual, and Samuel W7STF had to tell them it existed. It was a bare play triangle.
- **RX audio's switch and volume are on the web page**, not just in the API.
- **The remote relay can be told to drive only the pin you selected** *(Randy N4OPI)*. Until now both GPIO53 and GPIO54 were held as driven outputs whichever one was set to pulse — which is right when both are wired to relays, and wrong if you share the connector with a Unit GPS, because entering relay mode then drives a pin the GPS is transmitting on. Off by default. ⚠ Only turn it on when the unused pin is unconnected or biased by its own circuit: an undriven pin's level is decided by whatever is on it.
- **Documentation.** Five diagrams were added to the manual and are on the device as well as the website — the audio chain, the FT8 slot with DT and DTR marked, the WSPR cycle, the clock-source ladder, and what plugs into what. The clock-source list gained the radio's own clock, which it had been missing. The gesture tables now say which one is authoritative. And three pages now say not to install with the M5Launcher.

### Shipped in v1.20.3 — 2026-10-21

**A patch release, and one of its items is a correction you may need to act on: WSPR on 60 metres transmitted outside the band.**

- ⛔ **WSPR's 60 metre dial transmitted out of band — in every IARU region** *(Wolfgang DF1KZ)*. The entry was 5.287200 MHz. WSPR puts its signal 1400–1600 Hz above the dial, so that emitted around **5.2886–5.2888 MHz — about 63 kHz below the bottom of 60 metres everywhere in the world**. If you have run WSPR on 60 m on any earlier version, those transmissions were outside the band. The entry is now 5.364700 MHz, and **a stored 5.287200 is moved for you when the firmware starts** — changing the list alone would have fixed nobody who had already selected 60 m, because the choice is stored rather than read from the list each time. The other ten bands were checked the same way and are inside the allocation everywhere. Wolfgang reported it as a Region 1 problem; checking our own band plan showed it was worse than that.
- **The Tab5 now refuses to key the radio outside your region's band plan.** Every path that can put RF out is checked immediately before key-down — the FT8 burst, the WSPR burst, Antenna Tune on both screens, and power calibration — and it checks the **frequency actually emitted**, not the dial. If it refuses, it says why and nothing is transmitted. **It needs to know your IARU region**: set it in Settings, or let a GPS supply your grid. With neither it refuses, for the same reason both transmit paths already refuse without a callsign and grid. There is a switch to turn the check off if your licence gives you access the built-in table does not know about — it is a coarse table and has been wrong at a band edge before.
- ⛔ **A QMX+ whose GPS never gets a fix no longer keeps a wrong clock.** The radio reports a permanently fitted GPS from its own menu, and that report stopped the Tab5 correcting its clock — deliberately, because an inference of ours once corrupted a good radio's clock. A QMX+ here free-ran **3 hours 17 minutes** behind for a whole day under that rule. The Tab5 now asks the radio what time it thinks it is and sets it anyway if the answer is more than a minute out on two readings five minutes apart.
- **If your Tab5 has its own GPS and it is locked, the radio's clock is no longer used.** Both receivers were writing the clock and the one with no fix was dragging the one with a fix. The locked receiver wins.
- **The hourly internet time sync no longer throws away the fraction of a second.** It set the clock to the whole second *below* the real time, leaving it up to a second slow until the next sync. With a GPS on the Tab5 this was invisible — the satellite corrected it within the second. **Without one there was nothing to correct it**, and that error went into FT8 and WSPR slot timing.
- **Skip this exchange, and keep answering** *(Randy N4OPI)*. A Skip button ends the exchange in progress and leaves the robot running, instead of standing it down the way Cancel does. The station you skipped is not called again this session.
- **The robot declines a CQ that was aimed at somebody else** *(Randy N4OPI)*. `CQ DX` from a station in your own country, and a US state call when you are not in the USA, are no longer answered automatically.
- **Double-click a different caller to switch to them mid-exchange** *(Randy N4OPI)*.
- **"Show only CQ callers" hid the people answering you** *(Serhiy AA1SL)*. The filter was meant to hide stations already in a QSO with someone else; it also hid anyone calling *you*.
- **AM can be stored in a memory channel** *(Gyula HA3HZ)*. There was no reason for it missing — the slot could always hold it — the editor simply had no AM button. On a QMX running firmware 1.04 or later.
- **The on-screen keyboard painted the wrong keys gold.** `_` `-` `.` `,` `:` and the arrow keys lit up as soon as you typed. Only the shift key is highlighted now, and only while it reads `Abc`. The memory-channel keyboard also looked different from every other keyboard in the firmware; it does not any more.
- **The spot map's zoom list said "Me centred" and clipped it.** It says "Centred".
- **Three settings that were Tab5-only are on the web page**: the SelfSpotter switch, and the audio source and line-in gain. The audio pair had always been writable over the interface — the page simply had no value to show, so there was no control to set them with.
- **The diagnostic log was filling the SD card, and the SD card was stalling the browser.** Two log lines were being written continuously; the mirror that copies the log to the card then ran every half minute, and those writes held up the spectrum stream — 110 of them cost 40 seconds in one session, the worst single pause 3.3 seconds. The lines are gone and the copy is capped on time.
- **Downloading your configuration now says it contains secrets, at the moment you download it** — including your LoTW private key. It said so only in the manual.
- **When resetting the audio does not help, the Tab5 says the radio may not be receiving** rather than reporting success. A wedged QMX can stream perfect-looking audio containing nothing; every indicator stays green, and six hours of empty FT8 slots look like a dead band.
- **Every CAT command now leaves the firmware through one place** *(asked for by Jim, jpwatters)*. No behaviour changes; it closes a race where a command could be sent to a radio that had just been unplugged, and it is the seam a networked radio would need.
- **Documentation.** The manual now says in one place where to find the date (*Greg ZL4GW* — the main screen deliberately has none), stops confusing the Tab5's own GPS with the radio's, and the memory-channel mode colours it listed were wrong for two of the four.


### Shipped in v1.20.4 — 2026-10-22

**A patch release. Two of its items are corrections you should know about: the web interface could transmit without the band check that v1.20.3 added.**

> **Corrected after publishing, 2026-10-22 — the over-the-air update of this release did not work at first.** If you tried to update from the Tab5 and got *"could not reach the download (0xffffffff)"*, that was my mistake in publishing, not a fault in your Tab5, your radio or your network. I uploaded the flasher archive but not the firmware image the updater fetches, so the device asked GitHub for a file that was not there. It is on the release now and the update works normally — just try again. Nothing needs reflashing and nothing needs changing on the device. Reported by **Dennis WN4FLA**; earlier releases were unaffected. (The same message appeared back in v1.9.1 for an entirely different reason — that one was a real fault in the download code, and it stays fixed. This time the code was fine and the file was simply missing.)
>
> **If you downloaded a file called `qmx_panadapter_merged_v1.20.4.bin` from this release, please delete it and do not flash it.** It was attached by mistake and has been removed. It is a whole-chip image whose settings area is blank, so writing it to a Tab5 erases your WiFi credentials, callsign, memory channels, the QSO log, and your LoTW certificate and private key. Nothing needs it: the normal flasher archive writes the correct files, and updating over the air does not use it at all.


- ⛔ **The raw CAT command in the web interface could key the radio, with no band check.** `/api/cmd` carries a developer command that passes a CAT string straight to the radio; sending `TX;` transmitted on whatever frequency the dial was on. The band check added in v1.20.3 never saw it — that check finds transmit paths by reading the firmware's own source, and a command typed into a browser is not in the source. Anyone who could reach your web page could transmit. Every command arriving from outside the firmware now passes one place that reads what it would emit — the dial, plus the tone offset where one is given — and refuses it when the band plan does not allow it. Found here; nobody reported it.
- ⛔ **Radio Menus could start a transmitting test from a browser keystroke.** The radio's own Hardware tests menu holds the filter and SWR sweeps, SSB calibration and a diagnostics screen, and those key the transmitter — the diagnostics one at full PA voltage with the SWR protection off, by the radio's own manual. Pressing Enter on such a row, or `t` on the diagnostics screen, went through unchecked from the browser and from the Tab5. They are refused now, and the refusal says which tool it was. Your radio's own front panel still reaches all of them — that is where they belong, with a dummy load on.
- **An AM listening frequency can be stored in a memory channel** *(Gyula HA3HZ)*. v1.20.3 gave the editor its AM button; the frequency itself was still refused if it fell outside an amateur band, which is exactly where AM listening is. A memory is a receive target and receiving is not restricted — your QMX has its own **System config → RX outside band** for tuning there. So it stores now, and says it is a receive-only channel. Transmitting there is refused by the band check, which is the right place for that decision.
- **Messages that appeared behind the frequency keypad are visible again** *(Gyula HA3HZ)*. He reported it as "the response message appears behind the frequency table", and that is precisely what it was: notices were drawn on the screen while the keypad and the band popup are drawn on a layer above it. **Every** notice raised while one of those was open went unseen, not just the one that made him look — which is why the refusal above never gave him a reason.
- **Receiver audio on the Tab5 wandered in pitch** *(Samuel W7STF, on WWV's one-second tone)*. The playback rate is measured from the audio the radio sends, and it was re-measured every second — but the radio delivers in 40 ms bursts, so a one-second count of a *perfect* stream reads up to 4 % wrong, and the pitch followed that. It is measured over ten seconds now. On the bench the wander dropped from about 0.6 % to 0.03 %, roughly a thirtieth. ⚠ Measured on the bench, not yet confirmed by ear: 10 MHz was dead here, so there was no steady tone to listen to.
- **WSPR's deep decoding pass stays off, and the reason it was off has gone.** It was disabled in September because the decoder starved the capture task and the receiver went deaf. Measured again on this build, that no longer happens — but it now costs up to 107 seconds of the 120 second cycle, and whether it actually finds more stations is not measured. No change in behaviour; the instrument to settle it is in the tree.


### Shipped in v1.20.5 — 2026-10-23

**The spectrum and waterfall on the Tab5 were throwing away part of what they had already computed, and I had not known it. Plus a round of fixes and ergonomics from your reports.**

- **The Tab5 spectrum and waterfall now show you everything they decode** *(Samuel W7STF)*. Sam reported the spectrum stalling briefly on the Tab5 while the same picture in a browser stayed smooth. Measuring it properly turned up something worse than a display quirk: **fourteen of every hundred spectrum frames were being computed and then silently discarded**, and about a third of all waterfall rows with them. The drawing code waited twenty milliseconds for the display and gave up, while the display routinely holds it for a hundred and eighty. A lost waterfall row is a missing line of history, not a repeated one — the operator could see it as a 10 rows/second setting behaving like 5. The trace also reaches the screen about twice as often as before, and the display no longer spends frames redrawing numbers it has already shown. ⚠ It is **better, not solved**: what remains is how unevenly the display itself refreshes, which is also why the browser still looks smoother — it repaints sixty times a second against ten frames of data, and the Tab5 cannot.
- **The waterfall rate setting now moves the waterfall you are looking at** *(the operator)*. On the web page the control only ever changed the Tab5's carpet; the browser drew one row per received frame whatever it said. Both screens follow it now, using the same arithmetic, so they agree. The stream is a fixed ten frames a second, so ten is the ceiling of genuinely new rows — 20, 30 and 40 scroll faster by repeating the newest row, on both screens alike, and the setting's help text now says so instead of implying they add detail.
- ⛔ **A CW keying command could transmit without the band check.** The check added in v1.20.3 reads the firmware's own source to find transmit paths, and `KY` — the command that sends CW text — was not recognised as one of them. It is now, so keying from outside the firmware is refused where the band plan does not allow it. Found here; nobody reported it.
- **POTA and SOTA: the contact count was counting every activation you had ever made of that park** *(Bruce N9JCV)*. Activate the same reference on a second day and the panel opened already showing the first day's contacts, and saying the park was activated before you had worked anybody. POTA counts per UTC day, so that is what it counts now.
- **Your CQ says POTA while an activation is running** *(Bruce N9JCV)*. It did not, so nobody hunting parks knew you were in one. Field Day mode has always done exactly this — switch it on and every CQ goes out as "CQ FD" without being asked — and an activation simply was not using the same mechanism. It sends "CQ POTA" (or "CQ SOTA") for as long as the session is running, and goes back to normal when you stop it. Nothing to set, nothing to put back.
- **Tapping somebody who answered your CQ now works straight away** *(Don WB0LQW)*. It used to say "Busy: calling CQ" and make you stop the CQ by hand first, by which time the caller had often given up. Answering a caller is the whole point of having called CQ, so the CQ stands down and the exchange starts. Tapping a *second* station while you are already mid-contact with a first still refuses — dropping a half-finished QSO without being asked is a different thing.
- **The stations you skipped are listed, and you can take it back** *(Randy N4OPI)*. On the web FT8 page, under the grey-list line. Each call clears on its own as well as all at once. It is a separate list from the grey-list on purpose: that one is the software setting aside a station that cannot hear you, this one is your own decision, and one button should not quietly undo both.
- **A "Your state" field, so a CQ for another state can be passed over** *(Randy N4OPI)*. Next to Your grid in the web settings. Set it and the robot passes over a call for a different state; leave it empty and every state call is answered as before, because the radio knows which country you are in but not which state and must not guess. ⚠ **"CQ DE" is never read as Delaware.** Randy's own log settled that: the station he reported was sending "CQ DE WB4FIS EM70", and EM70 is Florida. There were fifty-one "CQ DE" decodes in that one file, from New York, California and elsewhere, and none from Delaware — they are all using DE in its old sense, "from". Treating it as a state would have cost him every one of those contacts.
- **An audio panel, one tap on the S-meter** *(Samuel W7STF)*. Sam counted four gestures to change the volume. The S-meter opens a panel with mute, the Tab5's speaker volume and the radio's AF gain, and it closes on a tap anywhere outside it. The **mute is instant both ways** — it had to be separate from the RX audio switch, because that switch only takes effect at boot, which is the thing that cost Sam fifteen minutes back in October. The panel also tells you plainly when RX audio was off at boot, instead of letting you move sliders against silence.
- **Bigger text and bigger targets** *(Samuel W7STF, Don WB0LQW)*. The frequency keypad's keys are larger with noticeably more space between them — a hand that is not steady misses by landing *between* two keys — and the pad is opaque while you type. The on-screen keyboards everywhere got larger key labels, after Don said he could not read them outdoors. The audio panel's text is sized to match.
- **The FT8 Options window no longer overlaps itself at the bottom right** *(the operator)*. The Fox/Hound control and the "Skip CQs not for me" checkbox were on the same row and drew on top of each other. Fox/Hound has its own row now.

### Shipped in v1.21.0 — 2026-10-25

**CW gets two tuning aids: a long press on the bandwidth puts the dial on the nearest CW signal, and a narrow audio filter sits on the CW pitch. The spectrum gains a peak-hold line, the audio panel gains RF gain and an AGC row, and the Tab5 can stop drawing and just serve the web page.**

- **CW-Tune: a long press on the bandwidth in the top bar puts the dial on the nearest CW signal** *(Samuel W7STF)*. It searches ±400 Hz either side of the dial and moves once, when you ask it to. A keyed carrier is absent as often as it is present, so a single spectrum frame decides by luck: it uses a per-bin maximum over the last **4 seconds** instead, keeps listening for up to 8 seconds on a quiet band, and accepts a peak at +3 dB over the median of the search window. ⛔ **It is never automatic.** An aid that moves the dial unasked cannot be told apart from a fault, and there is an open report of exactly that.
- **A narrow audio peak filter on the CW pitch** *(Samuel W7STF)*. **250, 150 or 100 Hz** wide at −3 dB, in the Tab5's own audio, after the mode filter and **before the AGC** — so the AGC rides the wanted note rather than the hiss either side of it. Measured at a 700 Hz pitch: the 100 Hz setting is 91 Hz wide and 32 dB down 500 Hz away, 150 Hz is 137 Hz and −25 dB, 250 Hz is 227 Hz and −18 dB. **Peak gain is 0 dB**, deliberately, so switching it on does not also change the volume. It is in the drawer under Radio > CW, under CW centre, and off by default. ⚠ It is not a second IF filter: the radio's own CW filter still decides what reaches the Tab5.
- ⛔ **CW audio arrived up to 60 Hz off the dial, and had for as long as the CW calibration trim has existed.** The peak filter is what made it audible — a 100 Hz peak is already past −3 dB 60 Hz away. The receive audio mixed at the CW offset while the spectrum mapped the dial through the offset **plus** your per-unit CW trim, so on a unit with a trim the speaker and the CW decoder were both out by that amount. Measured by capturing the receive audio and looking at where the tone actually was: 569.7 Hz before, 620.9 Hz after, against a predicted 625. **Only units with a non-zero CW calibration are affected**, and the error equals that number. Found here; nobody reported it.
- **Peak hold on the spectrum** *(Samuel W7STF)*. A second line showing the highest each point of the band reached in the last **1, 2, 3 or 5 seconds**, on the Tab5 and in the browser, running the same arithmetic on both. It is a sliding window, not a latch: a peak falls away on its own once it is older than the window, so the line stays a picture of the band instead of becoming a record of the past. That is what makes an intermittent signal — an FT8 station every 15 seconds, a CW operator between overs — visible seconds after the live trace has dropped back into the noise. Dim green on the Tab5, cyan in the browser.
- **RF gain and an AGC Fast / Slow / Off row in the audio panel** *(Samuel W7STF)*. Sam asked for RF gain in the panel to experiment with what reaches the ears. The radio's RF gain is 0–99 dB and the QMX stores it per band, so it is written when you let go of the slider rather than on every tick of a drag. **Fast** is a 1 ms attack and 30 ms release for CW, **Slow** is 5 ms and 400 ms, **Off** pins the gain at the AGC ceiling. Both gain figures used to sit at `--`: the panel asked the radio and painted once, while the answer arrived a moment later with nothing left running to draw it. It keeps looking for about ten seconds now, and re-asks if the first query was lost to a busy CAT link.

    ⚠ **Correction, 2026-10-27: the RF gain slider does not do what this said.** Taking the gain from 54 to 0 moved the spectrum noise floor **0.06 dB** over 81 frames. The radio accepts the command and reads the new value back — Stan KC7XE confirms `RG` is the right command and that the Band Configuration value is separate by design — but it does not reach the I/Q stream the Tab5 receives, and the spectrum, the decoders and the Tab5's own audio all come from that one stream. So it changes nothing you can see or hear on the Tab5. Whether it changes the radio's own audio output is with Stan. The AGC row in the same panel is unaffected and works as described.
- **Server mode: the Tab5 stops drawing its screen and keeps serving the web page** *(the operator)*. For running the radio from another room. Measured with a browser on the page throughout: **core 0 idle 10–13% → 67%, core 1 idle 42–56% → 72%**. The drawing is what costs; serving the page is about 1%. The browser is unaffected, because its spectrum and waterfall come from the DSP and not from the Tab5's canvases, and a browser listening to the audio overrides the suspend. Touch the Tab5 to come back. It is not remembered across a reboot, deliberately: a unit that boots dark looks broken. It is in the drawer under Device, and in the browser menu.
- **The swipe in from the left edge is a page picker, not a cycle.** It opens a list — Panadapter, FT8, FT4, JS8, WSPR — and you tap the one you want. The old behaviour stepped through three pages, so FT4 and JS8 could not be reached from it at all. The browser's Radio menu lists the same five. Choosing WSPR is what enables it; there is no separate unlock step any more.
- ⛔ **The Smoothing slider ran backwards, and the browser never applied it at all** *(Samuel W7STF)*. It was labelled **Alpha** and carried the coefficient itself, so moving it right made the trace *less* smooth. It is **Smoothing** now: 0 is off and higher is smoother, and the label prints the time constant as well, because the scale is linear in the coefficient rather than in time. The browser stored the setting and drew its trace without it; it uses it now, and the two screens agree. Your stored value is unchanged and an older config file still means what it meant.
- ⛔ **The Diagnostics page in the browser was refused by a guard that bought nothing** *(Randy N4OPI)*. Every request to it was turned away, and the browser discarded the refusal without showing it, so the page simply never filled. The guard is gone.
- **Tune snap in the browser moves the browser's own cursor** *(the operator)*. Clicking to tune snapped the Tab5's dial to the mode's grid but left the browser drawing the unsnapped position — the line as well as the label. Both now show where the radio actually went.
- **The browser waterfall no longer smears.** Its row smoothing was a fixed time constant while the row rate is yours to set, so at a slow rate each row carried up to ten times more history than the Tab5's. The constant tracks the rate now, and the two carpets look alike.
- **WSPR: the deep decode pass was never actually armed.** The setting existed and every sweep ran without it. It runs now, and on the bench it recovers about 16% more decodes — measured over two pooled blocks, which is a 1.5-sigma result, so treat it as an improvement that is real but not yet precisely sized. Separately, opening the WSPR page moved the dial but never set the radio's mode.
- **The CW audio trim is a CW thing and is no longer applied in the digital modes.**
- ⛔ **A crash in the WiFi co-processor driver after a command timeout.** The driver freed its synchronisation semaphore while its own receive thread could still reach it, which is a double free. Patched in our copy of the component.
- **Smoother drawing on the Tab5.** The display task's share of its core fell from 73.9% to 64.5–68.6%.
- **Web API: a request missing a required argument is refused instead of guessed, and FT4 opens in one call.** A call that asked for a page but not the mode used to land on FT8.

⚠ **Still open: a browser reply that says the station is busy when it is not** *(Randy N4OPI)*. Every reply the web page asks for now writes both its arrival and its outcome to the diagnostic log, which is what was missing. The refusal reaches the log but can take up to a second to reach the page, so a browser that polls inside that window shows the previous banner — a second candidate alongside a double-click arriving as two requests. Neither is proven.

Audio and binaural CW remain a **declared beta**.

### v2.4.1 — 2026-12-23

**A patch release: the WSPR waterfall in the browser, pen and Log buttons on the digital-text page, and fixes for PSK31 at low power and CW on a quiet band.**

**New**

- **WSPR waterfall in the browser**, with the station letters and the cycle times, the same picture as on the Tab5. The browser also shows the PA wattage.
- **Pen and Log buttons on the PSK31, Olivia and RTTY page**, as on the CW page: type a callsign, or open the log window *(Gyula HA3HZ)*.
- **A Modes button on the Panadapter** opens the mode picker, on the Tab5 and in the browser.

**Changes**

- **The WSPR waterfall starts to paint when you open the page.** Before, it stayed empty until the next cycle started *(Sam W7STF)*.
- **CW page buttons**: the pen is beside Log, and Clear is under Log. On the CW and digital-text pages the buttons move with the frequency scale when you move the split.
- **The MODE: title on PSK31 and JS8** shows the speeds first. A second tap on the title opens the mode picker.

**Fixes**

- **PSK31, Olivia and SSTV transmit no longer stops with "set the radio's SSB Input to USB" at low output power** *(Bryan N0LUF)*. The radio reads 0.0 W there although it transmits.
- **CW no longer fills the line with T and E on a quiet band.** A single E sent after a long pause can now be left out.
- **The mode picker on the Tab5 closes when you choose a mode in the browser.**
- **A transmit error that happens a second time is shown again.**
- **Browser log editor**: the other fields can be saved after you change a callsign.
- **Browser settings**: the Audio source choice is saved.
- **The WSPR wait message** no longer names FT8 when another mode still holds the memory.

**Built, not proven on air**

- The limits listed for v2.4.0 still apply.

**What can key the radio** - no change from v2.4.0. See the [unattended-TX inventory](https://github.com/SteffenLav/qmx-panadapter/blob/main/docs/unattended-tx-inventory.md).

Commits: `v2.4.0..v2.4.1`.


## Appendix - archived engineering notes from CLAUDE.md

These are the per-release notes that used to live in the `main` row of
`CLAUDE.md`'s **Branch state** table. They were moved here on 2026-09-17:
that one table cell had grown to 139 KB, about 31% of a file that is read in
full at the start of every session.

They are the engineering voice rather than the user-facing one - root causes,
hypotheses that were falsified on hardware, and the generalisation drawn from
each. They complement the release entries above, which stay authoritative for
what shipped. Newest first.

### Shipped in v1.22.0 — 2026-10-28

**CW and SSB contacts can be logged by hand, on the Tab5 and in the browser. Activation covers seven ?OTA programmes and writes each one's own ADIF file. A Scheduled events pane puts the contest calendar and the ?OTA schedule on one timeline.**

- **Log a contact (CW/SSB)** *(Gyula HA3HZ, Brian KB9WFS)*. FT8, FT4 and JS8 log themselves; CW and phone could not be logged at all. A new window on the Tab5 (settings drawer, keyboard shortcut 26) and in the browser (menu -> Log a contact) takes the callsign and the two reports; the frequency, mode, band, date, time, your own callsign and grid and the running activation reference come from the radio and the device. Reports arrive filled in from the mode — 599 CW, 59 phone — and clearing one logs without a report rather than with a wrong one. The window stays open after Log with the callsign cleared. Refused with no radio connected, because a record with no frequency is not a QSO.
- **Tapping a spot pre-fills the callsign** *(the operator)*. A tap in the spots lane opens the Log window with that station already in the field.
- **Activation covers seven programmes** *(the operator)*. POTA, SOTA, WWFF, IOTA, GMA, WCA and WWBOTA, each with its own reference style and qualifying count — 10 POTA, 4 SOTA, 44 WWFF. POTA, SOTA, WWFF and IOTA also get the dedicated ADIF field their uploader reads (`MY_POTA_REF`, `MY_SOTA_REF`, `MY_WWFF_REF`, `MY_IOTA`); without it an upload can be accepted and still not count.
- **Stopping an activation writes that activation's own ADIF** *(Brian KB9WFS)*. Named for the reference and the date, on the card — `OZFF-0001-20261028.adi`. That is the file you submit. Stopping from the browser used to skip the file silently; one code path now serves both surfaces.
- **The contact count shows on the Activation button** *(Brian KB9WFS)*, as `OZ-0001  3/10`.
- **Scheduled events** *(the operator)*. The contest calendar and announced POTA/SOTA activations on one timeline, soonest first, filterable to Contests or Activations. Tab5 (Activation window, shortcut 27) and browser (menu -> Scheduled). Fetched on demand, at most every 15 minutes — never a standing poll. A dead source is not an error: the last list stays up and the age line says how old it is.
- **Each sub-mode keeps its own frequency**. FT8, FT4 and JS8 have different calling frequencies on every band and shared one memory, so leaving JS8 on 14.078 and returning to FT8 landed you on 14.078.
- **The web Radio menu can select FT8** *(Randy N4OPI)*. Picking FT8 left you in whichever of FT4 or JS8 you were last in, and the FT8 entry greyed itself out — two faults, one symptom.
- **The browser shows the band preset in use** *(Randy N4OPI)*, as the Tab5's own button always did.
- **The "no decodes for 20 minutes" warning reaches the browser** *(Randy N4OPI)*. It was a Tab5 message only, so a browser operator saw an empty decode list and nothing saying why.
- **A reply refused because the Tab5 is not in FT8 now says so.** The message went only into a status field that is emitted while the FT8 screen is up — the exact condition being refused. The request is answered directly instead.
- **The waterfall no longer shows stale history.** WSPR and FT8 take the capture, so no waterfall row is written while you are on those pages; returning to the panadapter put the picture from before the visit back up as though it were live, under a dial that may have band-hopped. Both the Tab5 and the browser blank it on arrival. The WSPR page already did.
- **Every dial write is quantised to 10 Hz** *(Samuel W7STF)*; with tune snap Off the grid was 1 Hz.
- **A consecutive `.` in the frequency keypad is refused** *(Samuel W7STF)*, and so is a leading one.
- **The log viewer's Today/All choice is remembered** *(Bruce N9JCV)*, including across a restart.
- **The audio rate loop recovers from a starvation.** A long audio gap could leave the resampler pinned at its limit and off pitch with nothing to pull it back. A window reporting an impossible source rate is refused rather than averaged in, and a loop stuck at the limit re-locks instead of crawling back through a ~100 s time constant.
- **Five of the seven activation programmes could not be selected** from the picker that offered them, and WWBOTA did not fit its button.
- **RF gain says what it does** *(Samuel W7STF, mechanism confirmed by Stan KC7XE)*. It acts on the radio's own headphone and speaker audio, not on what the panadapter shows: in I/Q mode the Tab5 receives the raw 48 kHz stream from before the QMX's own DSP, so `RG` cannot reach it. Kept and relabelled.
- **SSB auto-tune, and its limit.** A long press on the bandwidth in SSB puts the dial on the nearest station. It finds the station reliably and converges from 1.5 kHz away, but SSB has no carrier: the only stable thing to measure is the edge of the occupied band, and that edge sits where the far operator's own low cut is — 100 to 400 Hz depending on the rig. Measured against a known carrier it is accurate to 10 Hz for a station cutting at 300 Hz and drifts with their filter either side. A low-cut trim is provided and the raw estimate is logged. Not a solved problem.



### Shipped in v1.23.0 — 2026-10-30

**Right-drag pans the spectrum, in the browser and with a BLE mouse on the Tab5. The JS8 panel shows stations, the conversation and a type box all at once. Spur suppression works for the first time since it was written, and the FT8/JS8 decoder is 2.2x faster.**

- **Right-drag pans the spectrum.** Hold the right mouse button on the spectrum or waterfall and drag sideways to move the window along the band; the dial does not move. Left-drag still tunes, so the two do not collide — left moves the radio, right moves the view. The browser had no pan at all before this, and the same gesture works on a BLE mouse connected to the Tab5. The picture slides under the pointer while the button is down and the pan is applied when you let go.
- **The JS8 panel shows all three panes at once** *(Ryan KK6DZB)*: stations, the conversation, and a type box you compose in. The Stations and Conversation tabs are gone — there is nothing left to switch between — and the old **Free text** button under Call CQ is gone with them. With a physical keyboard you type into the box in place; without one, tapping it opens the modal composer so the on-screen keyboard does not cover the field. The browser shows the same three. **Flush** stays, because it is an action rather than a view, and it still does not touch your log.
- **Spur suppression had never worked, and it was walking the dial up the band.** The 25 Hz offset it nudges the dial by is not on the QMX's 10 Hz grid, so every nudge was rounded and four callers that wait for the frequency to read back were left waiting. The dial crept upward over a session *(Steve KX7R: "that put an end to the stroll up the bands")*.
- **The S digit of the report you received is measured** *(Gyula HA3HZ: "not every signal can be a 59 or 599; since the device measures digital signal levels, it should be able to measure other signals as well")*. In the Log a contact window, on the Tab5 and in the browser, it comes from the S-meter's own 10-second peak hold instead of being a `9` every time. R and T stay at the mode default — no measurement here answers readability, and every synthesised rig on the air is T9 — and the report you *send* is untouched, because that is your judgement of a signal this device cannot hear. With no reading to hand it falls back to the mode default rather than offering S0.
- **A WWFF, IOTA, GMA or WCA activation called `CQ POTA`.** v1.22.0 added five programmes past POTA and SOTA and this one site was not swept, so every one of them went out under the wrong programme's name — wrong information on the air, not a cosmetic slip. Each now carries its own token. WWBOTA is six characters and FT8's modifier is at most four, so a bunker activation goes out as a plain `CQ`: that tells hunters nothing, where `CQ POTA` would tell them something untrue.
- **A finished QSO stopped reporting "Busy: working ..." forever** *(Bruce N9JCV)*.
- **The off-view marker arrow works** *(the operator)*. It now exists in the browser as well as on the Tab5, appears on both edges, is gated on the marker and the bandwidth rather than on the marker alone, and is actually tappable — the tap used to be swallowed by the spots lane's edge counter.
- **The spectrum no longer jumps when you pan.** The browser's waterfall is re-anchored when the viewport moves and the spectrum's averaging is re-seeded, so the content crossfades to the new window instead of snapping. The settle check that was supposed to do this never ran above zoom x1, which was the whole fault.
- **The passband dims while you drag it, in every mode.** It used to vanish, and only in CW.
- **A crash class is closed.** One unlocked table inside the WiFi co-processor's RPC layer was behind two different asserts seen in the field — one on the web server task, one on the SDIO receive task. Two tasks could claim the same slot and the second destroyed the semaphore the first was about to wait on. It has run 20 hours clean on my bench; the previous failures came within 7 minutes of boot.
- **The FT8 and JS8 decoder is 2.2x faster.** One of its two monitors had its hottest buffer in a 32 KB region the system reports as internal RAM but which is far slower to reach than cached PSRAM, and that buffer is copied twice per block, 93 blocks a slot. Moving it puts both monitors at 881 and 877 ms where one was 1968 ms — about seven points of one processor core returned on every FT8 and JS8 slot, and 15 KB of scarce internal memory back as well.
- **Hamlib rigctld is documented at last** *(Brian KB9WFS: "I can't find any mention of rigctl in the documentation so I had to find this message again to jog my memory")*. The Tab5 has been a Hamlib **NET rigctl** server on port 4532 since v0.9.6 with no user documentation anywhere. There is now a chapter, including Brian's own QLog recipe, and the limit nobody had written down: it cannot key the radio. There is no `set_ptt`, and `get_ptt` always answers "not transmitting", so set PTT to none or VOX and key the QMX the way you normally do.
- **The "no decodes for 20 minutes" message no longer blames the radio.** It led with "the radio may not be receiving" and told you to power-cycle the QMX. On a quiet band that is simply wrong, and a dead band is the common case: a wedged radio and an empty band look identical to this firmware, as its own detector cannot tell them apart. It now says the band is most likely quiet, that leaving it receiving is the right thing to do, and keeps the power-cycle hint conditional on a flash you have not cycled for.
- **One alternate JS8 speed can be decoded alongside the one you are using** — off the audio the normal slot already captured, one slot in five. ⚠ **Default off, and not proven.** It is receive-only by explicit refusal: an alternate decode reaches the conversation pane tagged with the speed that heard it, and nothing else. It never reaches the stations list, the QSO machine, the robot, transmit arming, PSK Reporter or the clock sync. No real station on another speed has ever been decoded with it — only my own encoder — so treat it as untested. Decoding all four speeds at once was measured at 118% of one processor core and does not fit.

### Shipped in v1.23.1 — 2026-10-31

**Five controls the Tab5 had and the browser did not: zero-beat, CW keyer speed, RIT park, output power and SSB auto-tune. A finished QSO no longer claims the other station never answered. And a boot where WiFi fails to start can no longer take the device down.**

- **Zero-beat from the browser** *(Ralph DL1HR)*. The Tab5 puts the dial on a signal with a long press on the BW label; a browser has no long press, so it is a **Tune** button in the top bar instead. One button covers both cases, because the device decides which to run: in CW it zero-beats the carrier, in USB/LSB it snaps to the far station's own filter edge. It is receive-only and one shot — it never runs by itself and it cannot transmit. It reports what it did: how far the dial moved, "on peak", or why it refused.
- **CW keyer speed, one click away, in CW only** *(Ralph DL1HR)*. It was reachable from the browser before, but only through the Settings panel — *"too complicate to quickly act when someone calls me"*, which is exactly when you need it. There is now a **Keyer** button in the top bar whenever the radio is in CW. The speed is sent to the radio and read back, so what you see is what the QMX accepted. **0** is on the list and is a real setting: it selects Straight Key mode, the quick way to key down for a tune-up. Note the decoded-CW line still shows the speed of the station you are *hearing* — the two are different numbers and now sit in different places.
- **Park a RIT offset and put it back** *(Roy KI0ER)*. Switching RIT off clears the offset, which is a different thing from standing it down for a moment. The Tab5 has had park-and-restore on a long press of the RIT pill; the browser now has it as its own button, which appears only when there is an offset to park or a parked one to restore. Both screens share the one parked value, so you can park on the Tab5 and restore in the browser.
- **Transmit power per band, from the browser.** The Tab5 has had this since September; the browser had nothing. The levels offered are the ones your own power calibration measured on that band, so there is nothing to type and nothing to guess — a figure the PA never produced is refused by name rather than quietly rounded to a neighbour. It will not write the PA while a transmission is in progress or while WSPR owns it; in that case the target is stored and the page says so.
- **A finished QSO no longer says the other station never answered** *(Randy N4OPI)*. After a completed contact the browser could show "QSO complete" and "*call* has not acknowledged" at the same time, and the second one stayed up for five minutes: *"I still see this conflicting information after a successful exchange."* The device keeps watching for a few minutes in case your final was missed, and that is worth keeping — but nothing ever ended the watch when the other station plainly *had* heard you. Now their RR73, 73 or RRR closes it, and a closing 73 of your own starts no watch at all, because reaching that point means you already had their acknowledgement. Going quiet still does **not** end it: a station that falls silent and then repeats the report is the case the watch exists for. The wording changed too — it says "Still listening for *call*", which is what is actually known.
- **A diagnostic could abort the device on a boot where WiFi failed to start.** If the WiFi co-processor does not answer at boot, the network stack is never created — and the heap watchdog's ten-second socket check does not fail in that state, it aborts. One reboot and the unit came back, so this shows up as a single unexplained restart about sixteen seconds after power-on. Seen once here. Running with WiFi switched off was never affected.

### Shipped in v1.24.0 — 2026-11-03

**A MODE: CW page, as a beta, and an internet radio player for when the bands are quiet. Audio and binaural CW graduate out of beta. Two-finger pinch now pans while it zooms, on both the Panadapter and the CW page.**

- **MODE: CW, as a beta.** A dedicated CW page: the radio's own decode ticker with squelch for a quiet band's endless lone `T`s, a copilot hint line that says what the copy *meant*, a station card, and two named macro sets — **General** and **Contest** — switched by a toggle at the bottom of the panel, placed there and away from the memory buttons on purpose so it cannot be mis-hit while working them. Keying the radio over CAT is confirmed working, off air. **There is no abort for a message in progress** — both `RX;` and a mode bounce were tried on the bench and neither stops an in-flight send, so a macro runs to completion once started. The page ships **on** as this release's own beta; turn it off with `cw_page_enabled = no` or `{"action":"cw_enable","on":false}` if you would rather not have it yet.
- **Web Radio.** An internet radio player on the Tab5 — search and genre filter over the radio-browser.info directory, six memory slots (tap plays, long-press stores), the station's live ICY title, and playback that keeps running in the background after you close the player. Decoded on the Tab5; the QMX and its I/Q are untouched.
- **Audio, and binaural CW, are no longer a beta.** First shipped in v1.16.0; tried, reported on, and settled.
- **Two-finger pinch now pans while it zooms**, on the Panadapter and the CW page. It always computed a pan from how far the midpoint between your fingers moved, but handed it to the same function a zoom-preset button uses — which recentres on the passband and threw the pinch's own pan away every time. Fixed: the pinch gesture now keeps the pan it computed.
- **Pinch-zoom and one-finger pan now work on the CW page too** — previously restricted to the Panadapter page from before the CW page existed.
- **Three-finger hold toggles CW's own Simulation Mode**, the same gesture FT8 already used for its simulator.
- **A genuinely real trailing letter on a quiet band is no longer lost.** The CW decoder's noise squelch could hold a real `E` or `T` forever if nothing settled it before the band went quiet — "`CQ TTTTTTTT DE`" rendered "`CQ D`". A time-based flush now releases it after a short wait with nothing new arriving.
- **The diagnostic log on the SD card now keeps its history, instead of deleting it** *(Michael K Johnson KZ4LY)*. It used to rotate at 5 MB and throw away the previous generation, about 10 MB total regardless of card size. It now moves into a `history/` folder on rotation and is only pruned, oldest first, once the card's free space drops under 50 MB.
- **A manual FT8 pounce now gives up on a busy target immediately**, the same as the robot already did *(Gyula HA3HZ)*. It used to wait roughly 7.5 minutes before moving on.

Audio graduating out of beta does not include the 3.5 mm line-in path, which is still a declared beta.

### Shipped in v1.24.1 — 2026-11-03

**A two-fix patch on v1.24.0: an FT8 CQ-answer reboot, and a manual pounce that held on a station that had actually signed off.**

- **Fixed a reboot when answering a CQ caller on FT8** *(Randy N4OPI, Rick Trommer W5NR)*. Tapping a station calling CQ could crash the Tab5 with a stack overflow; replying to CQ was the one path affected.
- **A manual pounce now lets go of a busy target that signed off with RRR, not only RR73 or 73** *(Gyula HA3HZ)*. Many stations close a QSO with a bare RRR and no separate 73; that was read as still busy, so a target who was actually free kept holding your pounce.

### Shipped in v1.24.2 — 2026-11-04

**WSPR decoding dead after a visit to FT8 is fixed for good. Two new CW page controls: a TX offset shortcut and Semi QSK break-in delay. A pileup crash and an RRR bug fixed. Plus a one-frame screen flash, found and fixed the same night it was introduced.**

- **WSPR could stop decoding entirely after a visit to the FT8 page, for the rest of the session** *(Gyula HA3HZ and others)*. FT8's memory pool and WSPR's own capture buffers were landing side by side in PSRAM, so when FT8 later freed its pool the memory couldn't join back into one contiguous block big enough for WSPR's candidate search. WSPR now waits for FT8 to fully release its memory before claiming any of its own.
- **CW TX offset, from the CW page itself.** A new button beside Park opens a popup to shift your transmit frequency away from zero-beat on the station you're calling, without touching the dial.
- **Semi QSK — the radio's CW break-in delay — is now exposed in the settings drawer** *(Michael K Johnson KZ4LY, Gyula HA3HZ)*. Six modes (Off/Auto/Contest/three Custom units) plus a 0-999 delay value, read from and written straight to the radio.
- **Tap the WPM number for direct numeric entry**, instead of stepping one WPM at a time with +/-.
- **A new `{SERIAL}` macro** for a send-time contest serial number, and an `{RST}` placeholder for a signal report.
- **Fixed a crash from clicking into an FT8 pileup** — a manual reply built from a pileup row could overflow the stack.
- **Fixed WAIT_RPT reading a bare RRR as a signal report instead of a direct acknowledgement** *(Gyula HA3HZ, Randy N4OPI)*.
- **The help screen links to the full online manual**, not only the on-device pages.
- **A one-frame cyan screen flash**, introduced while chasing the WSPR fix above, found and fixed before it shipped: a boot-time memory diagnostic was doing a full PSRAM heap scan with interrupts off.
- **esp_hosted's SDIO driver now survives a failed memory allocation instead of crashing the device.**
- **A full SD card can now recover on its own**: history pruning used to run only on a log-size trigger, so a card that was already full before that triggered could never free space.
- **Downloading or uploading a file in the SD browser now mutes the Tab5 speaker for the duration**, the same protection the diagnostic log mirror already had.

### Shipped in v1.25.0 — 2026-11-09

**The MODE: CW page is now also on the web, at parity with the Tab5. The CW page's band-plan fence covers the Digi sub-band too, on both screens — and closes the one gesture (a spot tap, from the browser) that could still tune outside it. Contest logging, manual callsign entry, and an automatic sidetone fix.**

- **CW on the web.** The browser now shows a CW panel when the Tab5 is on the CW page: "MODE: CW" in the top bar, the band-plan strip drawing CW+Digi only (not Phone), a "Switch to CW" entry in the Radio menu, six tap-to-send macro buttons plus a free-text box (`{MYCALL}`/`{PARK}`/`{CALL}`/`{RST}`/`{SERIAL}` all expand here too), a pencil icon to edit each macro, the General/Contest toggle, and a **Set contest…** button. Also corrected the FT8/FT4/WSPR menu entry colours, which had drifted from the Tab5 drawer's own constants.
- **Contest logging.** A contest name, set from the web CW panel or `[cw] contest =` in a config file, is written as ADIF `CONTEST_ID` on every CW QSO logged while it is set, alongside the actual serial sent (`STX_STRING`) and received (`SRX_STRING`) — not an assumed or invented one. Mutually exclusive with ARRL Field Day logging.
- **Manual callsign entry on the CW page.** The station card now shows "tap to enter a callsign" when nothing has been heard, and a pencil icon beside it always opens the same manual-entry keyboard — including to correct a wrongly auto-adopted call without first dropping the contact.
- **The CW page's band-plan fence now covers Digi, not just CW** — on the Tab5 and from the web. CW is legal inside the digital sub-band, but digital modes are not legal inside the CW one, so the old CW-only clamp was denying spectrum you are actually allowed to use. The band-plan strip, the band-plan drag/slider, and every tuning path (tap, drag, keypad, spot tap, band preset) now agree on the same CW+Digi range. ⛔ **The band-plan slider could also be dragged until its own edges hung half off the strip**, even though its centre was correctly clamped — fixed to behave like a scrollbar thumb, stopping once either edge reaches the track.
- **Spots on the CW page are CW-only**, not CW+Digi, even though Digi is in reach for tuning: tapping an FT8/FT4 activity spot would switch the radio's mode away from CW, which this page has no business offering.
- ⛔ **The web's own tap-to-tune, keypad entry and band presets could tune the CW page outside its band-plan fence entirely** — found while tracing the spot-tap report above. Unlike every Tab5 gesture, the browser's `set_freq`/`set_band` endpoints never routed through the CW-page clamp at all. Both now do.
- **40 m's Digi segment was 24 kHz short of where FT8 actually operates.** The coarse band-plan table's Digi range (7040–7050 kHz) matched the printed IARU Region 1 allocation for narrow-band legacy digimodes, but FT8's worldwide standard dial — 7074 kHz, the same in every region — sits above it, inside what the table called Phone. Widened to 7040–7078 kHz (Region 1 and Region 3); does not affect transmit-legality checks, which use the whole-band edges, not this sub-segment split.
- **The sidetone's Absolute/Relative setting now switches itself.** Entering the CW page checks the radio's `Sidetone abs/rel`, and if it reads Relative, switches it to Absolute and mirrors the **QMX volume** slider into **Sidetone volume** (15% floor, so it can never go fully silent) — so turning down your receive volume no longer takes your keying monitor with it. Leaving the page restores Relative. Does nothing if the radio is already Absolute.
- **RBN and DX cluster spots moved off a persistent connection onto periodic spothole.app polling**, the same pattern SOTA spots already used — band-filtered, 60-second period backing off to 900 seconds if unreachable. One trade-off: spothole's feed carries no signal-strength field, so the SNR column for an RBN/cluster spot now reads 0.
- **A CW decode-ticker misclassification is fixed**: the very last character of your own macro send was being shown as received (cyan) rather than sent (orange), every time.
- **The CW macro-set toggle (General/Contest) now stays in sync** between the Tab5 and the web regardless of which one last changed it.
- **A jumpy two-finger pinch-zoom on the CW/Panadapter pages is fixed** — the waterfall was clearing itself on almost every tick of an active pinch; it now freezes at its last scale during the gesture and clears once, cleanly, when it ends.
- **Dead Zoom/Tune controls on the FT8/JS8 top bar now hide outright**, matching Band/Mode/BW/RIT, instead of sitting there doing nothing.
- **A real bug in the web FT8 grey-list view is fixed**: a hand-skipped station and an auto-grey-listed one were shown — and cleared — as if they were the same list.

### Shipped in v1.26.0 — 2026-11-10

**Noise reduction and an auto-notch in the browser, at no cost to the Tab5. Each band remembers its frequency and its mode across a restart. The CW page gets a Log button, a STOP for queued text, type-ahead sending from the browser and a band guard on every send.**

- **Web DSP: noise reduction and auto-notch in the browser** *(Samuel W7STF)*. The web page can clean the audio that **Listen** plays. **Speech model** (RNNoise) is for SSB and AM voice. **Spectral** follows the noise floor in each 47 Hz slice of the audio and also works on CW; CW always uses it. **Auto-notch** finds a steady carrier in about a second and filters out up to four at once. Low, Med and High; Med is the default. All of it runs in the browser, so it costs the Tab5 no CPU and no memory. Measured on real SSB at Med: noise between words about 13 dB down with the speech model, 5 to 10 dB down with Spectral. Measured on real CW: gaps of 60 ms and longer reach the level's limit (6 / 12 / 19-20 dB), and a strong note is 0.3 dB down. It adds about 0.1 s of delay; the notch adds none. ⚠ **Spectral on SSB and the auto-notch are measured, not yet judged by ear on a live band.** The speech model on SSB and Spectral on CW were both heard live. See [Web DSP](mkdocs/guide/web-dsp.md).
- **Each band remembers its frequency and its mode, across a restart.** The per-band frequency used to last only until power-off, and the mode was never recalled: USB on 20 m stayed USB on 40 m. Both are now stored. A band you have not visited starts in LSB below 10 MHz and USB above.
- **CW type-ahead from the browser** *(Ralph DL1HR)*. A new box on the web CW page: Space keys each word, Enter keys the rest, and you can continue to type while the radio keys. The Tab5 holds up to 256 characters and gives the radio the next part only when the radio's own buffer is empty. **Stop** drops what the radio has not been given yet. ⚠ Tested in a host harness; not exercised separately on the radio.
- **A STOP button on the Tab5 CW page.** While text is queued, the status line becomes a red **STOP - drop N queued**. The part the radio already holds still runs to the end, because the QMX has no command to stop it.
- **A Station row and a Log button on the web CW page; Name, QTH and Remarks in the log window** *(Gyula HA3HZ)*. Type the other station's callsign in the browser, so `{CALL}` works on a signal too weak to decode. **Log this contact** opens the log window with the callsign and report filled in. The three new fields are written to ADIF as `NAME`, `QTH` and `COMMENT`.
- **A Log button on the Tab5 CW page** *(Gyula HA3HZ)*. One tap above the station card, where it used to be a trip through the settings drawer.
- **A CW macro touch can be abandoned** *(Gyula HA3HZ)*. The left-edge grip lies in front of the first three macro buttons, so a swipe that started there sent a macro. A sideways slide of about 40 px now abandons the touch, and a slide to the right from near the left edge opens the page picker.
- **A tap on the left or right edge grip opens its drawer**, as a Bluetooth mouse click always did. The bottom grip is unchanged.
- ⛔ **CW sent from the Tab5 now passes the band guard.** FT8, FT4, JS8, WSPR and Antenna Tune were checked; a CW macro or typed text was not. It is now refused outside your region's band plan. ⚠ **Behaviour change: with no IARU region set, CW send is refused**, as FT8 already was. Set the region, or a grid for the Tab5 to work it out from. A paddle or key on the QMX is not checked, because the radio keys itself.
- **Web Tune shows its result** *(Ralph DL1HR)*. On a quiet band the Tune button answers "listening" and moves the dial up to 8 seconds later. The Tab5 showed that result; the web page did not. It does now.
- **The Tab5 waterfall adds no rows while you transmit CW** *(Bryan N0LUF)*, including when you key by hand, so your own signal is not painted over the band. ⚠ Implemented; not yet measured against a hand key. The browser's waterfall is not covered.
- **SSB Tune refuses fewer good signals.** In the test set it accepted 93 % of the signals it should and now accepts 96 to 97 %; the signals it wrongly refused all had a 200 Hz pitch. Not re-graded on live SSB.
- **The web page says when it is out of date** *(Gyula HA3HZ)*. After an update a browser could show its own stored copy of the page with the old controls. The page now checks and shows a banner. ⚠ Proven in Chromium only, not in Firefox.

**Fixes**

- **The web spectrum could stay dead for a whole session.** The task that feeds it was created once, at the moment the Tab5 has the least free memory. When that failed, browsers connected and received nothing. Seen in 12 of 573 starts on the bench. It is now created when a browser connects.
- **A spectrum frame could be written into the next web reply** after a browser left, which corrupted that reply. Measured in 4 of 11 test rounds on v1.25.0; 0 of 40 after the fix.
- **A web command longer than 255 bytes was cut and refused as "bad json".** The limit is now 1024 bytes, and a longer one is refused with a reason.
- **The CW page kept the Panadapter's band-plan strip** when you arrived from a zoomed view, and showed "Digi | Phone" with no CW segment.
- **60 m no longer has its own sideband rule.** Every band below 10 MHz starts in LSB.

**Documentation**

- A new chapter, [Web DSP](mkdocs/guide/web-dsp.md).
- The [Web API](mkdocs/reference/web-api.md) page had about 25 errors, some of them old: wrong status codes and reply bodies, a WebSocket frame described as 1026 bytes when it is 1063, and a Python example that no longer worked. All corrected against the code, and the CW actions added.
- Gesture, tuning-step, mode-colour and page-picker descriptions corrected in the manual and the PDF.

**Known, not fixed**

- One capture showed the first CW message after a QMX power cycle held by the radio for 33 seconds and then sent ahead of the next one. It has not been reproduced and the cause is not known.
- The web audio stream carries 1 to 3 short holes a second (11 ms each) when the Tab5's WiFi is busy. With noise reduction on, the browser patches them.

### Shipped in v1.26.2 — 2026-11-12

**Each band keeps its own dB range. Web noise reduction keeps the voice at its level. The bottom-bar clock no longer freezes, the whole S-meter opens the audio panel, and CW text stays clear of the watermark.**

**Tab5 and web**

- **Each band keeps its own dB range** *(Samuel W7STF)*. Min/Max was one setting for all bands. When you leave a band, the range on screen is stored for it, and you get it back when you return - on the Tab5 and in the browser. A band you have not visited yet starts with the range you arrive with. Stored in its own NVS record, so band memory is not reset by this upgrade.
- **Web noise reduction keeps the voice at its level** *(Samuel W7STF)*. Measured on three real SSB recordings as the loss of the speech alone (speech power minus pause power): about 1 dB with Spectral, and 1.5 / 2.7 / 3.4 dB with the speech model at Low / Med / High. That gain is now added back after NR, so only the background goes down. The noise that NR removes is not made up. CW is not changed: the note lost only 0.3 dB.

**Fixes**

- **The bottom-bar UTC clock no longer stops for up to 11 seconds and then jumps.** The second was dropped whenever the display was busy for more than 20 ms, which happened most on the CW page. The clock is now drawn by the display itself. The same fault could leave the I/Q-mode warning hidden for a whole session; that is fixed too.
- **A tap anywhere on the S-meter opens the audio panel.** The bar and its tick marks took the tap, so only the space to the right of the bar worked.
- **The CW page redraws less.** The CW pane and the decode box are no longer redrawn on every waterfall step; only the waterfall that shows is. The decode box is now solid instead of 90 % see-through.
- **CW decode text, and the CW page's decode box, end before the watermark** at the right edge of the screen. The panadapter's CW line is 70 characters (was 72) and the CW page's is 60 (was 63). The build checks both against the watermark's position.
- A memory leak on eight web commands that returned early is fixed (about 100-200 bytes a call).

**Known, not fixed**

- One capture showed the first CW message after a QMX power cycle held by the radio for 33 seconds and then sent ahead of the next one. It has not been reproduced and the cause is not known.
- The web audio stream carries 1 to 3 short holes a second (11 ms each) when the Tab5's WiFi is busy. With noise reduction on, the browser patches them.

### Shipped in v1.26.1 — 2026-11-11

**WSPR decodes every cycle again: from v1.24.2 to v1.26.0 the WSPR page decoded the first cycle after it opened and then nothing. The WSPR search is a third faster. The web spectrum follows your dB range, TX power is a slider in the Radio menu, and the web top and bottom bars are cleaned up.**

**Fixes**

- ⛔ **WSPR decodes every cycle again** *(Samuel W7STF)*. From v1.24.2 to v1.26.0 the WSPR page decoded the first cycle after you opened it, then logged `NO MEMORY for the candidate search` for every cycle after that, so it looked like a bad antenna or a dead band. The receiver now takes all the memory it needs once, when you open the page, and allocates nothing during a cycle. If the memory is not there, the page says so once, with the numbers. On the bench: 22 cycles and repeated page re-entries with no failure, against 4 failures in 4 cycles on v1.26.0.
- **The WSPR search is a third faster: 8.3 s instead of 12.8 s.** While the WSPR page was showing, the Tab5 kept drawing the hidden panadapter behind it and took about a third of the processor the decoder runs on. That time now goes to decoding, two searches per cycle.
- **A memory leak on every visit to the WSPR page is fixed** (16 KB a visit). The same fault, smaller, is fixed in the WiFi scan, WiFi on/off, the Reader page, the QMX terminal and the Bluetooth start. The firmware build now refuses this fault.
- **The web spectrum follows the dB range** *(Samuel W7STF)*. The browser drew the spectrum on its own fixed scale and ignored the floor and ceiling set on the Tab5. It now uses them (with **F** off, as on the Tab5).
- **The web WSPR page shows only the controls that work there.** Mode, BW, Zoom, Tune and RIT did nothing on the WSPR page, or were refused, and are no longer shown. **Band** stays and lists the WSPR bands: a pick does what the WSPR page's own band button does.
- **The FT8 boot self-test says SKIPPED, not FAIL, when it cannot get memory** - for example when the Tab5 starts straight into the WSPR page. It used to report that as a decoding fault.

**Web page**

- **TX power moved from the top bar to the Radio menu**, as a slider with one stop per level your Calibrate Power sweep measured - 0.1 W steps where the radio has them. The top bar no longer scrolls sideways.
- The top bar's frequency and S-meter, and the bottom bar's clock, are smaller. The bottom bar shows the WiFi network name; the signal strength is in its tooltip. **Miscellaneous** is now **Misc**.
- The bottom-bar menus are never taller than the window; on a short window a menu scrolls instead of losing its top.

**Documentation**

- The [Web DSP](mkdocs/guide/web-dsp.md) chapter link on tab5.lav.dk works again, and the site now publishes itself on every release.

**Known, not fixed**

- One capture showed the first CW message after a QMX power cycle held by the radio for 33 seconds and then sent ahead of the next one. It has not been reproduced and the cause is not known.
- The web audio stream carries 1 to 3 short holes a second (11 ms each) when the Tab5's WiFi is busy. With noise reduction on, the browser patches them.

### Shipped in v1.14.2

**v1.14.2 (2026-09-16/17) - the MQTT client was contending with taskLVGL for core 0, and it was doing it from boot regardless of whether SelfSpotter was ever opened.** ⭐⭐ Randy N4OPI reported general sluggishness "since v1.13.0" - the first release to ship SelfSpotter - including with the map screen closed, which a rendering-cost theory alone could never explain. `net/pskr_self.c`'s esp-mqtt client runs at esp-mqtt's Kconfig **default priority 5**, above taskLVGL's 4, with `tskNO_AFFINITY` - so it could float onto core 0 and preempt the UI thread on every incoming PSK Reporter publish, for the whole session, because the feed connects at boot independent of the map ever being opened. Pinned to **priority 3, core 1** (`CONFIG_MQTT_TASK_CORE_SELECTION_ENABLED` + `CORE_1`, both `sdkconfig` and `.defaults` so a `fullclean` can't drop it) - no IDF-tree patch needed, this one is pure Kconfig. Verified: client still connects, a live `cpu_owners` sample shows no more mqtt_task contention. **Not yet confirmed by Randy on his own hardware** - that's the actual test. ⭐ **`cat_set_mode()` had no `s_poll_paused` guard** - the one blocking CDC writer in `cat.c` without one. Randy: the web UI's "find open slot -> Apply" hung on "Applying" and lost CAT contact about half the time, needing a QMX power cycle, only mid-QSO/CQ-run. `cat_set_mode()` is called from `ft8_tx_arm()`'s Digi pre-flight and `wspr_tx.c`'s pre-TX mode set, both outside `ft8_tx`'s own lock, so it could race an already-ACTIVE burst's `TX;`/`TA;` writes on the same pipe - exactly the "mid-exchange, ~50%" shape. Now refuses cleanly instead of colliding, same as every other CDC writer already does. Also fixed the web UI's flatly wrong tone-apply warning text (said a change would be refused while transmitting; it's actually queued and auto-applied - the other half of what Randy reported) and added an 8s client-side Apply timeout. ⭐ **Gyula HA3HZ: "output power was so low" right after Calibrate Power finished, and the slider that would have explained it went unnoticed.** `output_power_area_refresh()` defaulted an unset per-band target to the LOWEST calibrated step and wrote it to the radio unconditionally - exactly the state right after calibration, which only measures the voltage->watts curve and sets no target of its own. Now reflects the radio's own current voltage when nothing is persisted (calibration already restores the pre-calibration voltage on its way out, so the write becomes a no-op), falling back to the HIGHEST step rather than the lowest if genuinely unknown - a wrong-direction mistake should read louder than expected, never silently near-zero. **SelfSpotter**: coastline decimation was picking points by INDEX across giant fused landmass rings (Italy is not its own ring - it's fused into one Africa+Eurasia polygon), so a peninsula's shape-defining vertices were exactly the ones a fixed stride skipped, rendering as a box (operator: "almost a square box"). Now decimates by ON-SCREEN DISTANCE instead, so detail survives regardless of a point's position in a 7,700-point ring. Zoom ceiling raised 10x -> 50x past where the coastline data still shows real detail; drawer couldn't scroll (content overran the panel ~60px, Flush was silently clipped off the bottom with no scrollbar hint) - fixed, and decluttered (dropped "Age" heading, hid the empty grid-warning row). Header line added (Gyula: a screenshot with no callsign/time/freq in it "doesn't convey much information" on its own) - reads the same sources the rest of the UI already trusts (`settings_get_my_callsign()`, `cat_get_frequency()`, `time(NULL)`/`gmtime_r()`), not new ones. Screenshot downloads now carry a timestamped filename instead of a fixed `ss.bmp`. **Colour audit** (a four-palette sweep found "amber"/"green" meaning three different hexes in three different places): CW/Digi/WSPR collapsed into `ui_theme.h`'s shared palette (was a hand-shifted brighter fork kept in sync only by a comment); live-spots-lane mode tags now use the shared palette instead of inheriting the spot's source colour (needed a second LVGL label per spot - LVGL 9 dropped the old inline `#RRGGBB text#` recolour markup); `UI_COLOR_MODE_USB` brightened (0x8B3A2B -> 0xD9634B, was nearly invisible on the near-black backgrounds it's used against). Network drawer's spot checkboxes reordered/coloured to match what `spots_lane.c` actually draws. **Waterfall scroll speed** (operator: "is wf speed always the same or where do i set it?") - was a compile-time `#define`; generalised a dead diagnostic leftover (`render_set_waterfall_2x()`, unused since the feature it served was removed) into a real 1x-4x drawer setting, persisted, exported/imported with config backup. Spectrum/S-meter cadence untouched either way.

### v1.14.0

**v1.14.0 (2026-09-16) - Calibrate Power, and the WSPR PA-voltage story finally settled.** ⭐⭐ **Calibrate Power** (`power_cal_modal.c`, new this cycle): sweeps Max. PA voltage through 45 points (1.0-12.0 V) on a **dummy load**, keying a real TX;/TA;/RX; DiGi carrier (the same primitives WSPR/FT8 use) at each, and records the measured `PC;` output per band. Two designs were tried and measured WRONG before this one: QMX SWR Tune mode scales power independently of Max. PA voltage (every reading low by the same factor), and a bare CW `TX;` with no tone produces zero RF at all (a naive 3-reading-agree stability check was fooled by three identical zeros). Persisted per band, read by `power_cal_voltage_for_dbm()`/`power_cal_list_watts()`/`power_cal_watts_for_voltage()` (all in the same file) for every other control this cycle touches. ⛔ **45 steps (up from 23) cost real flash and RAM margin** - see `PWRCAL_STEPS` in settings.h and the taskLVGL stack bump (8192->12288) already in this branch-state history two cycles back. ⭐ **The declared-power dropdown used to fuzzy-match a standard dBm's NOMINAL wattage against the nearest calibrated point within 3 dB - backwards for a "declare what you actually do" feature.** A radio whose calibration topped out at 3.6 W (35.6 dBm) fell within 3 dB of BOTH 33 dBm (2.6 dB away) and 37 dBm (1.4 dB away), so "37 dBm (5 W)" was offered and labelled with 5 W nominal text while the radio only ever produced 3.6 W. Operator, 2026-09-16: *"I see 37 dBm (5 W) but I am not able to do that? ... the whole idea here is to be as precise as can be - this is research... not a candy store."* Fixed by inverting the direction: `power_cal_dbm_for_watts()` classifies a REAL measured wattage to its nearest LEGAL WSPR dBm step (the exact rounding rule `wspr_proto.c`'s own `pack_grid_and_power()` already applies to whatever gets transmitted - **the WSPR wire format cannot carry anything else**, confirmed by reading the packer, not assumed) and `power_cal_voltage_for_dbm()` only considers calibration rows that classify to the TARGET step, breaking ties by closest-to-nominal rather than lowest voltage (lowest-voltage was tried first and picked a materially worse representative - 3.3 W over 3.6 W for the "37 dBm" bucket - operator caught it by eye: *"why?"*). Every real wattage now classifies to exactly one step; the fuzzy "within 3 dB, else refuse" tolerance is gone entirely. Same classification now used for `render_results()` (the modal's own table) and the WSPR page's live "PA X.X V" line, so all three surfaces agree. ⭐ **The retired "Protect finals" 6.0 V guard was retired TWICE, and the first attempt missed the actually-live code path.** 2026-09-15's fix disabled `wspr_pa_guard_engage_if_pending()` (a secondary, wait-loop-driven engage helper) - the PRIMARY mechanism, `wspr_pa_guard_update()`, called every WSPR cycle from the slot loop and gated on the still-default-true `wspr_pa_reduce` setting (its own Tab5 toggle had already been deleted, leaving it invisible AND unreachable), kept force-writing 6.0 V regardless of Declared power's own calibrated voltage - hardware-confirmed 2026-09-16: Declared power set to 23 dBm/2.3 V, PA read 6.0 V, and `wspr_pa_guard_ready()` held the burst waiting for a reduction nobody asked for. Both the engage branch and the readiness gate are now neutered (dead code kept inline for history, matching this file's own established pattern); the restore-if-pending path is deliberately left live so a radio reduced by a PRE-fix session still gets its voltage back. ⭐ **A second, independent bug was racing the first**: `output_power_area_refresh()` (the general, mode-agnostic Output power slider, also new this cycle) wrote Max. PA voltage unconditionally on every band-change/drawer-open, with no concept that WSPR might currently own that register - so WSPR's own declared-power write and Output power's own re-apply landed 52 ms apart in the capture log, and whichever the CAT poll task drained last won. Gated on `!wspr_rx_running()`, with a hand-back call when leaving WSPR so Output power's target reasserts the instant WSPR stops owning the register. **Output power is now hidden entirely on the WSPR page** (`drawer_sec_visible()`) rather than left visible-but-inert - operator: *"the Declared power will ALWAYS win in WSPR ... remove the Power slider completely ... we dont listen to it anyways"*, the same "a bright control that does nothing is a broken promise" rule `drawer_sec_visible()`'s own header already states for the FT8-only sections. The standalone "Calibrate Power" button next to Antenna Tune is DELETED (`DRAWER_TUNE2_H` 136->72) - both Declared power and Output power now grow their own "Recalibrate this band" button once calibrated, closing the last duplicate entry point; every "PA X.X V" surface (drawer hint, WSPR TX burst-start log, WSPR page's live line) now also states the real wattage, and the WSPR page's live PA line is recoloured to the SAME red/amber/green thresholds (`WSPR_DBM_CAUTION`/`WSPR_DBM_LIMIT`, moved to `wspr_tx.h` so both files share one definition) as the Declared power dropdown, replacing the retired guard's stale "confirmed/pending/unprotected" scheme. ⭐ **Uwe DL8UG's `geo_coords.c` rebuilt from an authoritative cty.dat-style source** (`tools/gen_geo_coords.py`): ~580 hand-curated prefixes -> ~4,100 generated ones, plus `geo_coords_iso_for_call()` (ISO 3166-1 alpha-3) wired into the SelfSpotter map's LIST tab as a new sortable column. Measured cost, isolated by a real test-merge before merging for real: **zero DIRAM/stack impact** (PREFIX_COORDS is `static const`, lives in flash/rodata - identical DIRAM before/after), but **~74 KB of flash**, taking the app partition from 4% to 2% free (`0x400000` budget). `dxcc.c`'s own smaller, separate A3 table (~190 entries, DXCC-entity-granular - Hawaii/Alaska/Sardinia keep distinct tags rather than collapsing to parent-country ISO) was measured and deliberately kept rather than pruned: removing it recovers only ~1.9 KB, not enough to matter against the 74 KB, and pruning it would have cost that granularity for no real gain. Every dropdown sharing the generic `drawer_dropdown_cmap_open_cb` now unfolds fully (no scrollbar) - the fix the Sleep dropdown already had, extended everywhere once the Declared power dropdown grew enough real rows to need it.  **Older releases: the per-release engineering notes that used to continue here are archived in [docs/version-history.md](docs/version-history.md) under "Appendix - archived engineering notes from CLAUDE.md" (v1.12.4 back to v0.15.3). That file is the authoritative changelog; this cell is a pointer to the CURRENT release and the two before it, not a complete record. Keep it that way - when a new release lands, move the oldest entry here into that appendix.**

### v1.12.4

**v1.12.4 (2026-09-10) - one bug, twelve releases old: tapping a spot moved the spectrum away from it.** ⛔ **`still_view_follow_dial()` HAS FIVE EXITS AND ONE OF THEM DID NOT PAY ITS `dsp_set_zoom()`.** The jump path with the passband still fitting - the HOLD case, which is what a spot tap normally is - called `sv_apply_pan_hz()` and then plain `return`ed. That function is a pure state setter with several callers and deliberately does NOT publish, so every consumer of `ui_get_pan_offset_hz()` (axis, spots lane, VFO cursor, passband tint, RIT marker) moved to the new absolute window while dsp kept extracting the OLD baseband slice. The trace was displaced by EXACTLY the distance dialled away before the tap. Operator, 2026-09-10: *"it stays on the spotline but the spectrum and wf shifts several kHz"* - and that is the diagnosis in his own words, because the spot line is an OVERLAY and the overlays were the half that worked. ⚠ **Only at zoom > 1**: at x1 the view is the whole capture window, the pan is pinned, and there is no pan to leave unpublished - which is how it survived from **v1.10.6 to v1.12.3, twelve releases**. ⭐ The irony worth keeping: it was INTRODUCED by `3d5e31f`, itself the fix for *"a picked spot only re-frames when it would not fit where it is"* - a correct fix that added a new exit, and the new exit was the one that did not pay. **The rule is now in the comment: every exit that moved the pan owes a `dsp_set_zoom()`.** Nothing else changed in this release.

### v1.12.3

**v1.12.3 (2026-09-10) - everything reported in the first day of v1.12.2.** ⭐⭐ **THE WEB "FREEZE" IS THE microSD WRITE HOLDING THE SPECTRUM STREAM, AND IT IS ENORMOUS.** Measured on hardware with the radio on CW and a card mounted: diag mirror **3107 / 9783 / 14767 / 29610 ms** writing 4096 B; cw transcript 286 / 10103 / 3815 ms. ⛔ **MY FIRST ATTRIBUTION WAS WRONG AND ONLY THE NUMBERS SEPARATED THEM.** I blamed v1.12.2's own #323 fix, which took `mirror_cw()` from once-at-boot to every 30 s - but the DIAG mirror is the worse of the two and has run on that cadence since #153. Right mechanism, wrong culprit. ⚠ Only the SPECTRUM and waterfall stop: spots keep arriving over the `/api/status` poll, which is not paused, and that is exactly why it reads as a freeze rather than a dead page. **Shipped**: background card writes defer while `webserver_ws_client_streaming()` - a real *is anyone watching* test, NOT `webserver_ws_is_paused()`, which is a shared boolean with ~29 callers and says nothing about whether anyone is looking. Bounded at `WS_DEFER_MAX_MS` (3 min) so a crash still reaches the card. **6x rarer, SAME severity** - the underlying slowness is the documented SD-vs-WiFi contention. ⛔ **THE OPEN QUESTION**: the pause exists to protect the write by quieting WiFi, and the write takes 30 s *with the stream already paused*, so it may be buying nothing while costing the whole freeze. An ALTERNATING test is built behind `SD_PAUSE_EXPERIMENT` (at 0) and **could not run** - the card entered the permanent `err=0x5` EIO state ~2 min in, so all five samples were FAILED writes (`ok=0`) that timed a failure, not a write; the figures looked decisive and are worth nothing. ⚠ **`idf.py -DFOO=1` sets a CMake variable, NOT a C define** - grep the binary for the log string before trusting a test build. ⛔ **#381 FIXING DIRK'S OWN v1.12.0 REPORT CAUSED HIS v1.12.2 ONE.** Band hopping was moved above the page's visibility guard under the right principle - a radio action must not depend on which screen is displayed - but that removed EVERY gate, and *the receiver is not running* was the only thing the old placement had been implying. A stored hop mask then wrote WSPR dials to the radio mid-FT8. Now gated on `wspr_rx_running()`; "running" is the right test and "visible" never was, since the drawer, a modal and the Reader all hide the page. ⛔ **#382 THE PA RESTORE WAS FIRE-AND-FORGET, AND IT DEFEATED ITS OWN WATCHDOG.** `wspr_pa_guard_release_pending()` sent the restore and cleared the record of what was owed in the same breath - so `wspr_pa_guard_periodic_check()`, added in v1.10.9 for exactly this, opened with `if (back == 0) return;` and could never see anything to do. A lost write there is the EXPECTED case: it fires as the operator leaves WSPR, while CAT carries the mode change, the frequency write and the IQ re-assert, and an MM write is refused when crowded. The record now stands until the RADIO confirms. Same shape as Uwe DL8UG's CW peek/commit fix. **#379** returning to WSPR is not a dead page - a capture can only start on an EVEN UTC MINUTE, so arriving mid-cycle waits out the remainder (measured: up at 34 s, capture 86 s later = 120-34; **nothing special about 86**). Carpet dims to 40 % with a countdown. **#377** the CW strip called `lv_obj_move_foreground()` on ITSELF on every text change, so it climbed above the drawer, every modal and the Reader; now stands down under the QMX-wait predicate, re-derived every tick. **#380** the ADIF fallback asked `s_last_today == 0`, a different question from *did anything render*; now asks the visible count. ⛔ **#383 I PUT THE DROPPED-LABEL COUNT ON THE EDGE COUNTERS AND WAS CORRECTED**: `edge_l_click_cb()` calls `tune_to_spot()`, so those label a NAVIGATION control and the number must mean what the tap does. Reverted, reason recorded in `spots_lane.c`. The gap is real and still open - the Tab5 labels 9 of 32 where the browser labels 14 (`MAX_LABELS` 16 / `LABEL_ROWS` 3 vs 4 rows uncapped) and a dropped label gets no line either. ⚠ NOT VERIFIED: #381 and #382 are built and flashed but never exercised in the situation they fix.

### v1.12.2

**v1.12.2 (2026-09-10) - a fixes release, and two of them are things earlier releases said were working when they were not.** ⛔⛔ **THE CW TRANSCRIPT WAS NEVER WRITTEN TO SD WHILE WiFi WAS ON, AND v1.12.1 'FIXED' IT BY ADDING A WARNING THAT SAID SO.** `mirror_cw()` had exactly ONE caller, inside the continuous work burst, and `park_snapshot()` turns that burst off the moment WiFi comes up - so `cw_decode.c` staged bytes for ever and nothing drained them. **The fix is Uwe DL8UG's, sent as a patch and applied nearly as written**, and all three of its parts were verified against the tree first. ⭐ **The part worth remembering is the peek/commit split**: `cw_decode_take_pending()` drained the staging buffer BEFORE the caller knew the write had succeeded, so one transient `SDFAIL err=0x5` discarded the text for ever - while the diag mirror sitting beside it has always advanced its cursor only on success. Two writers doing the same job by different rules, one of them wrong. Safe by construction: `cw_decode_clear()` does not touch the staging buffer and `sd_pend_putc()` only appends, so the first n bytes at commit are exactly the n peeked. ⭐ **And the 3-strikes `s_slow_stopped` was PERMANENT for the session** - sometimes within 4 minutes of boot, after which nothing in RAM reached the card again. Now a doubling backoff, 30 s -> 5 min cap, that never gives up; the same argument `park_snapshot()` already makes about not unmounting, one level up, because the contention is INTERMITTENT. ⚠ `UI_SD_SNAPSHOT_ONLY` is no longer set there: it means *live mirroring unavailable*, true of a stop and false of a backoff. ⭐⭐ **VERIFIED ON HARDWARE, AND THE VERIFICATION FOUND THE NEXT BUG.** `cw-decode.txt` grew 564 -> 682 -> 729 -> 736 B on the 30 s cadence with WiFi ON and a card mounted, carrying real off-air CW (OE5POP, 20 wpm). Reading the file back showed **three sessions welded onto one line**: a line's CRLF is written when the NEXT line starts (the stamp carries the time of the line's FIRST character), and `s_sd_line_len` is RAM, so a reboot loses 'a line was open' while the file keeps the unterminated line. Not new and not Uwe's patch - but his fix is what makes it MATTER, because the file is now appended to all session. `mirror_cw()` checks once per boot whether the file ends in a newline, **reading the FILE rather than any flag we keep**. The reboot after it produced ZERO welds against the three above it. ⭐ **Generalise: download the artefact and READ it.** Byte counts growing proved the feature ran and said nothing about whether the output was right. ⛔ **#376 - THE WSPR DECODER WAS STEALING THE RADIO'S AUDIO, AND THE RECORDED DIAGNOSIS WAS WRONG.** It said the capture armed late so the required DT was negative and unreachable, and proposed letting the DT search go negative. The late arm costs nothing - the pre-ring backfills the boundary-to-arm gap sample-exactly. What kills the decode is that the audio is SHORT. Measured off the `FT8 arm: head=` line's own deltas, nominal 12.000 smp/ms: **pinned core 1 + deep ration 0 = 12.007/11.995/11.988 (0.03 % lost); pinned + ration 14 = 11.952/11.941 (0.49 %); UNPINNED + ration 14 = 11.937 ... 11.834 (up to 1.4 %)**. ⭐ **A missing fraction of the audio is a RATE error, not an offset**: 0.5 % over a 110.6 s transmission is 0.54 s of slip, ~0.8 of a symbol; 1.4 % is 1.5 s, more than two. A 162-symbol matched filter started at ANY dt walks off its own tones before the end, which is why every candidate failed at every dt with the Fano search at its ceiling. **`wspr_dec` and `wspr_rx` were `tskNO_AFFINITY`** - the only heavy tasks in the system free to land on core 0, where `audio_task` (pri 6) services the QMX's isochronous IN endpoint and taskLVGL owns ~74 %. FT8 pinned its equivalents to core 1 in v0.18.0; WSPR never did. Both pinned now. ⛔ **HALVES IT, DOES NOT CURE IT - AND THE RESIDUAL IS NOT SCHEDULING**, which also rules out the other recorded fix ('arm from a timer / raise priority'). **Zero `DROPPED=... (ring full)` lines all session**, so `fft_task` kept up; the samples went missing **at the USB wire** (`RX pairs/s` 47,958 -> 47,775 with the deep pass on) while the decoder was not even on core 0. What is left is a shared resource - PSRAM bandwidth (USB DWC DMA buffers are in PSRAM), L2-cache thrash, GDMA - i.e. the **#284/#285** family, not the scheduler. #367's deep pass stays OFF until that closes. ⭐ **The ration is runtime-settable now**: `/api/cmd {"action":"wspr_guards","deep":N}`, default 0, and `python tools/wspr_rate.py <capture>` reads the rate out of a capture; the firmware also prints `rate=11.941 smp/ms  <-- AUDIO LOST` in the arm line. Before this, expensive-vs-cheap could only be compared across a reflash - which on this bench also wedges the QMX, so the two states had never been measured on the same band in the same hour. ⚠ **That dev action defaulted every guard field rather than persisting it**, so a call setting only `deep` silently turned the NEAR guard ON and changed what the experiment it was setting up would measure. Caught live one cycle later from its own `guards now:` line. A field that is not mentioned no longer moves. **Also**: the decoded CW line really does go when you leave CW (#368 - it is FIVE LVGL objects and the stand-down named two); WSPR letters/time drawn under the correct cycle (#369); marks stream as they decode with a rolling alphabet and a 3-minute carpet (#372/#373/#374/#375); Clear actually clears (#374); the Tab5 wakes on the page it was left on (#371); manual callouts render as blockquotes in the PDF and carry their KIND on the device, list continuation and heading size fixed (#364/#365/#366); and Randy N4OPI's schematic corrected - **J1 is a 3.5 mm stereo audio jack**, the radio-side jack is still 2.5 mm and the patch lead unchanged. ⚠ NOT VERIFIED: nothing here has been on the air except the CW transcript, which was.

### v1.12.1

**v1.12.1 (2026-09-09) - a feedback release, and the remote power-switch modification documented.** ⛔ **The WSPR page's Band button opened the PANADAPTER's band list and retuned the radio** - the top bar's Band hit zone is `x 0..180` up to 200 px deep and v1.12.0 moved the WSPR band button underneath it, so a pick wrote an FT8 frequency to the QMX while WSPR carried on capturing and labelling spots with the old band. Root cause was TWO functions owning `LV_OBJ_FLAG_CLICKABLE` and disagreeing, with the 1 Hz one winning; the follow-up (`59e3622`) is the one worth remembering - **the fix was applied at the mode TRANSITION and a Tab5 that BOOTS into WSPR has no transition**, so nearly every user would have met the unfixed version. Now `top_bar_apply_mode()` takes no argument, derives from `ui_mode_get()`, and is re-applied at 1 Hz. Full write-up in the quirk section above. ⭐ **#360 WSPR letter markers, through SIX operator corrections** - LVGL labels in the decode list's own font, letters by TONE left to right, an `S` column first in the list, drawn wholly BELOW the cycle boundary with the cycle's UTC time at the left. Two lessons generalise: **a `?` needs `score >= 2x the cycle MEDIAN`** because the candidate finder saturates its 20-slot quota with its own noise floor (measured: eight entries within 7% of each other), and **a mark too crowded to place honestly is LEFT OUT** - a marker whose position is a lie is worse than a missing one. Drawn +2.2 Hz high because a WSPR signal is 4.4 Hz wide and the decoder reports its LOWEST tone. **FT8**: a reply now fires the moment a message addressed to us decodes (`ft8_qso_msg_is_for_us()`) instead of after EVERY candidate in the slot - the hold deadline is 1,960 ms and a busy band overran it (Gyula HA3HZ; ⛔ NOT a v1.11.2 regression - `git log v1.11.1..v1.12.0` over the FT8 files is three commits and none touches timing, so what he sees is decode LATENCY). **`cat_set_frequency()` never checked `s_poll_paused`**, so a band change during a 79-tone TX burst was answered `?;` and lost (Randy N4OPI); deferred into `s_pending_freq_hz`, last one wins, and the operator pause is REFUSED rather than deferred. **Docs**: Randy N4OPI's power-switch schematic is in the manual with his permission - the 2.5 mm jack you fit to the radio, the PC817C interface, and why only G53/G54 are offered (`G0`/`G1` are the keyboard's I2C bus; the Dupont header is unkeyed and sits beside 12 V IN, which was Randy's own reason for dropping it). ⚠ The on-device Reader renders an image as `[image] <alt>`, so that build guide is written as tables and prose and the picture is a bonus, not the content. ⚠ NOT VERIFIED: the FT8 reply timing, the deferred band change, band hopping and the CW items have all been fixed and NONE has been exercised in the situation it fixes - they need one FT8 session on a busy band with a hop and a mid-burst band change. ⛔ **This cell skipped v1.11.2, v1.11.3 and v1.12.0** - `docs/version-history.md` is the authoritative changelog and this cell is a pointer to recent work, not a complete record.

### v1.11.1

**v1.11.1 (2026-09-05) - decoded CW, from the radio's own decoder.** Uwe DL8UG wrote in having already built it himself: the QMX decodes CW in its own microcontroller and hands the text over CAT with `TB;`, so this is one more slot in a poll that was already running and the Tab5 does NO decoding. ⭐ **`TB` is in the 1_03 CAT manual as well as 1_04** - no firmware gate, unlike AM and Tune. ⛔ **The radio's buffer is 40 characters and is NOT circular** - the manual says it "simply discards any new incoming characters" - so it must be polled on a steady cadence (2/s) rather than read on demand; at 20 WPM it fills in ~24 s and what is lost is lost silently. ⭐⭐ **THE NOISE WAS NOT WHAT I ASSUMED, AND MEASURING IT IS WHAT FOUND THAT.** 864 characters over 20 min of live 20 m: **`*` was 23.6%**, the single most common thing arriving, and it is not a character at all - it appears nowhere in the manual's decodable list, so it is the decoder's "could not resolve" marker. E and T together were **8%**, so the first squelch was targeting the wrong thing. `*` is dropped outright (it can never be real text); long runs of E/T are dropped as runs, short ones released, because TEST and BETTER must survive. **A dropped run leaves ONE SPACE** - without it "CQ TTTTTTTT DE" came out as "CQDE", caught by the host harness. ⛔ **The wpm is THROUGHPUT, not keying speed** - it counts the gaps between words, so it reads low in a real QSO; a true speed needs element timing and the radio hands over finished characters. Hence "~" and "??" rather than a number. ⛔ **ONE line model, in cw_decode.c, not in ui.c** - both screens draw it and the device sends the browser the line ALREADY RENDERED (grid, wrap position, gap), because two copies of "where does the next character go" drift the moment either changes. ⛔ **The web updater first went inside `if (screen === "ft8")`** - the tidy place beside the other status fields, and the one place it could never run, since this is the PANADAPTER's line; the API was sending the text correctly the whole time. **Also**: Restore from SD reads BOTH `qso.adi` and `qso.prev.adi` (Gyula HA3HZ renamed his backups to the name the firmware itself writes and was told "nothing to restore"); a Grid column on the Tab5 log; and the relay tooltip no longer names a PWR_ON/GND **jack** the QMX does not have (Randy N4OPI) - GPIO53/54 cannot float because gpio_relay_init() holds them as driven outputs from boot, deliberately. ⚠ An SDIO/WiFi restart (`sdio_is_write_buffer_available: SDIO slave unresponsive`) fired ONCE at 58 s, 24 s into the first-ever TB polling; it did NOT recur in a later 20-minute CW run with 605 TB responses, but the poll rate was cut 5/s -> 2/s in between so one event cannot separate coincidence from cause. That path is NOT the one patched in 2026-08-16 (`sdio_write_task`) - it is a different give-up with its own restart. NOT VERIFIED: nothing here has been on the air, and the web line has not been seen rendered.

### v1.11.0

**v1.11.0 (2026-09-05) - the SD backup learned to restore, and the log became searchable.** All from ONE report (Gyula HA3HZ) plus one of Randy's. ⭐⭐ **THE IMPORTER WAS NEVER THE FAULT - HIS LOG NEVER REACHED IT.** Two of my own explanations were tested against his real files on real hardware and BOTH falsified: records over ~500 bytes being skipped (his are 180-247 B, one per line) and the upload wedging httpd the way the LoTW forge fetch once did (27/52/91 KB all import in under 1.3 s, and four concurrent uploads WITH the spectrum WS streaming never dropped a frame). The actual gap was structural: **`sd_archive` could only ever write qso.adi TO the card**, so a log lost to an erase-and-reinstall needed a PC, a browser, and knowing the file was there. His words were the diagnosis - *"the application doesn't detect backwards"*. `sd_archive_read_adif()` + `adif_log_import_from_sd()`, reachable from the Tab5's own log window (POTA has no laptop) and the web Files menu. ⭐ **THE CARD IS A MIRROR OF THE PRESENT, NOT AN ARCHIVE - and that bit US on the bench.** Two records were deleted, the Tab5 was reflashed, and the BOOT mirror synced the card 25 -> 23; they then existed nowhere and were only recovered because a backup happened to be on the build machine. `keep_previous_adif()` keeps the old copy as **`qso.prev.adi` whenever the log SHRINKS** - rotating on every write is worse than useless (the ADIF mirror fires once per QSO, so two more contacts push the deleted one out of both files), and size is the test because records are only ever appended. ⭐ **"added: 0" WAS A LIE, and it is the same bug class the config import already carries a comment about** (Brian WA6JFK erased his unit over an "applied: 0" that meant a bad file): nothing-new and nothing-readable are opposite outcomes that looked identical. Now found/added/duplicate/unreadable. Cap 256 KB -> 1 MB (PSRAM body), both error paths return JSON (the HTML error page reached `r.json()` as a raw SyntaxError), and `HTTPD_SOCK_ERR_TIMEOUT` mid-body is retried rather than fatal. **Search on BOTH screens**, terms ANDed, substring; country is searchable although no ADIF field stores it, via the same `dxcc_lookup()` the row renders. **Row-select + Export selected** (web) exports each record's ORIGINAL bytes, not a re-serialisation of the visible columns. **A finished QSO waits in the browser** (Randy N4OPI): it goes to `web_r` - a record of an EVENT - and is the only entry there that does not expire, because nobody clicked for it. Both obvious designs were rejected first: holding the engine in DONE blocks the next QSO (what forced the 20 s expiry onto the sticky TIMEOUT), and freezing the display lies about live state. ⛔ **THREE Tab5 layout faults, ALL found by the operator in screenshots I never took** - the search box ate the title from the header strip, the keyboard came up in LVGL's default white because `ui_theme_style_keyboard()` is only ONE of the four things the house keyboard needs, and the new row pushed the buttons off the bottom because panel height is one shared budget. **Generalise: pixels are not verifiable by reading code, and the operator does the looking** (see feedback_dont_simulate_to_verify_ui - do NOT enable sim mode or force a state to see a UI change). NOT VERIFIED: nothing here has been on the air.

### v1.10.9

**v1.10.9 (2026-09-05) - the decode-list jump root-caused for real, WSPR's PA guard made reliable, and a new GPIO relay feature - all from one groups.io feedback pass.** ⭐⭐ **THE REAL DECODE-LIST JUMP CAUSE WAS `display:none`, NOT THE BOX'S SIZE.** v1.10.8's fix sized `#ft8-status` against one "worst case" string and Randy N4OPI immediately found it still jumping on ARMED/TX. Three more iterations chased box width/packing/height before the actual culprit surfaced: `box.style.display = idleRx && !web_r ? "none" : ""` was toggling the box between ABSENT (0 height) and PRESENT (~7rem) on every idle↔busy transition - no fixed-height rule anywhere touches that, because the box isn't merely resized, it's removed from the layout entirely. Every hide path (idle, sticky-timeout clear, Cancel) now uses `visibility:hidden` instead, so the footprint is always reserved. Landed at `height:4.6rem` (was tried at 7rem first, cut down once the operator called out "almost a half box height" of dead space once the real jump was gone). Along the way: the TX countdown moved out of the truncatable status string into its own `#ft8-countdown` badge (`armed_secs` in `/api/status`) so it can never be ellipsis-cut - the "(~1..." Randy asked about was exactly that. Cancel now calls a real `web_result_clear()` (new, zeroes `s_web_reply_result_us` instead of setting a 20s-TTL "QSO cancelled" message) and hides the whole box for the same 1.5s window the sticky-timeout clear already uses, so no stale poll can flash anything back up. ⭐⭐ **THE WSPR PA-GUARD RESTORE WAS FIRE-AND-FORGET, AND I SHIPPED A REGRESSION FIXING IT, CAUGHT LIVE WITHIN A SECOND.** Dirk DK7CVD's "stays at 6V after leaving WSPR" traced to `wspr_pa_guard_release_pending()` queuing the restore CAT write and clearing `wspr_pa_saved_x10` to 0 in the same breath, with nothing ever confirming the write landed. Fix: `wspr_pa_guard_periodic_check()`, called every ~15s from `cat.c`'s poll_task, confirms and resends. **First version undid an ACTIVE WSPR reduction mid-session** - `saved_x10 != 0 && cur == target` is the NORMAL ongoing-session state, not just the "restore lost" state, and nothing about those two numbers alone tells them apart; caught live on the bench (log: reduce, then a wrongful "still owed, resending" ~1s later while the operator was watching the countdown). Fixed by gating on `wspr_rx_running()` - a settings-based check (tx_en && pa_reduce && duty>0) was tried and REJECTED, because entering WSPR forces `wspr_tx_en` off but leaving does not reset it, so settings alone cannot tell "actively running" from "left behind". Also fixed the WSPR countdown appearing to hit zero and restart on the first cycle (Dirk's other report): the PA-voltage query used to only fire once the first 120s cycle began, so an early-due burst could be held (`cat_get_pa_voltage_x10()` returns -1, "not answered yet") and correctly rerolled to a later cycle - but the browser's countdown only learns of the reroll on its next poll, so it visibly hits 0:00 first. `cat_query_pa_voltage()` now fires the moment `wspr_rx_tx_schedule_reset()` turns TX on, giving it the whole cycle instead of whatever's left of the current one. **Both fully verified on hardware, not just written**: a real 11.5V → 6.0V → 11.5V round trip, each step confirmed against the radio's own CAT read-back (`cat: Max. PA voltage read back: 11.5 V`), plus a live-watched countdown that stayed smooth instead of resetting. **New: `util/gpio_relay.c`** - GPIO53/54 whitelisted relay pulse (Randy N4OPI, for remote QMX power-cycling after a firmware upgrade - see #74). Both pins confirmed genuinely free before use (`BSP_EXT_I2C_SDA/SCL` in the m5stack_tab5 BSP header; NOT the keyboard's I2C bus, which is GPIO0/1 on a separate port). `/api/cmd {"action":"gpio_pulse","pin":53|54,"level":1|0,"ms":N}`, bounded 50-5000ms, one pulse at a time, resting LOW. Web UI control under Miscellaneous - confirm dialog removed per operator request ("an additional and unnecessary step"), and a real bug found along the way: the bar's own document-level "click anywhere closes every open menu" handler was swallowing clicks on the control's own select/input/button, so only the first click ever did anything before the whole menu vanished - fixed with `e.stopPropagation()` on the row. NOT VERIFIED: the QSO-Complete-stays-visible-until-dismissed request (Randy) - explicitly deferred, both obvious implementations (freeze a stale display, or hold the engine in DONE longer) have real downsides and needed the operator's call rather than a guess.

### v1.10.8

**v1.10.8 (2026-09-03) - a crash shipped and fixed in the same cycle, on a new bench.** ⭐ **First release built on the Ryzen 7 5800H box** ([[project_handoff_20260903_ryzen_migration]]) - ESP-IDF v5.4.4 + all 11 standing patches verified via `check_patches.py`, dev bench re-verified by MAC on COM5 (was COM3 on the old laptop). ⭐⭐ **THE DRAWER-SCROLL PROTECTION SHIPPED IN v1.10.7 CRASHED taskLVGL, AND IT WAS FOUND, ROOT-CAUSED AND FIXED THE SAME DAY IT WAS REPORTED.** `drawer_scroll_cb()`'s `LV_EVENT_SCROLL_BEGIN` handler called `lv_indev_wait_release(indev)` - forcing the touch driver to treat the finger as already lifted mid-gesture, so a slider or the close-swipe could not steal the scroll. Three reproductions, all identical: `Guru Meditation Error: Core 0 panic'ed (Instruction access fault)`, `MEPC=0x00000008`, task `taskLVGL`, inside `anim_completed_handler` (`lv_anim.c:590`) - an animation's own `completed_cb` corrupted to the literal integer 8. **Two hypotheses were tested and FALSIFIED on hardware before the real cause was found**: pan/pinch interference (reproduced with pan proven NOT active - operator was "super careful"), and IDF heap-poisoning-visible corruption (`CONFIG_HEAP_POISONING_LIGHT`, silent every time - the corrupted struct lives inside LVGL's OWN tlsf arena, one big block from `heap_caps_malloc`, so IDF's per-block canaries never wrap the individual sub-allocations inside it; `lv_mem_test()`, LVGL's own arena-integrity walk, was ALSO silent, ruling out arena corruption too - only a live allocation's PAYLOAD was hit). **Root cause found by patching the actual crash site**, not by more theorizing: `lv_anim.c`'s `anim_completed_handler` was temporarily guarded to log `var`/`exec_cb` instead of calling a callback pointer under `0x1000`, turning every future occurrence into a clean log line instead of a reboot. Every one of ten logged hits shared the IDENTICAL `var` and `exec_cb` - `exec_cb` decoded to `lv_obj_get_scroll_y` (`lv_obj_scroll.c:126`), i.e. **LVGL's OWN built-in `scroll_y_anim`**, not any of our animations. That pointed straight at `lv_indev_wait_release()` interrupting LVGL's own indev press/release state machine mid-scroll, which is what colides with the library's own momentum-scroll-throw lifecycle on the same object. **Fix: the call is gone.** `s_drawer_is_scrolling` (already read by the close-swipe check) is enough on its own - sliders and checkboxes were never actually exposed, since they already have `LV_OBJ_FLAG_SCROLL_CHAIN_VER` cleared and so can never chain a touch into the drawer's own scroll to begin with. Both temporary diagnostics (the `lv_anim.c` guard, a `lv_mem_test()` poll timer) were stripped before this release; the underlying fix is real code, not diagnostic scaffolding. ⭐ **Also fixed, both flagged NOT YET VERIFIED ON THE AIR**: the web spectrum could draw against a stale frequency axis if the 1 Hz `/api/status` poll missed a beat after a band/mode change (Samuel W7STF - spectrum bins and the viewport that says what frequency they are arrive on two different channels, WS vs poll; now blanks itself after a few missed polls instead of showing a plausible lie) and a WSPR spot hopped to a new band could be PUBLISHED to wsprnet.org under the wrong band, because the upload read the dial at send time rather than at decode time (Kevin KQ4DTX). **New: ADIF restore** (Randy N4OPI, after an erase-reinstall left him no way back to his worked-station history - config restore has never touched the QSO log, on purpose) - `POST /api/adif/import` merges a raw ADIF file by `CALL+QSO_DATE+TIME_ON` (re-importing is a no-op for what's already logged), normalises pretty-printed multi-line records to this project's one-line-per-record convention before writing, and defaults to advancing the QRZ/eQSL/LoTW upload cursors past the restored count so a restored history is not re-sent as new (`mark_uploaded=0` opts out). **Web: the decode list stopped jumping during an exchange** (Randy N4OPI) - `#ft8-status`'s `min-height` now reserves its own measured worst-case height (idle vs. a synthesized full exchange line + stat boxes + outcome sentence, measured in a real browser, byte-identical from ~700px viewport width up) rather than letting the box's content-driven height push the list below it around; earlier STICKY/pinned attempts at this exact problem failed for a DIFFERENT reason (an out-of-flow overlay covering content below it) that does not apply to an in-flow `min-height`, which was the thing that made this fix safe to take a second run at. **The "QMX cannot display this" caption is gone** from the hatched dead-band on both screens (operator's call, superseding an earlier request from Samuel W7STF to only move it) - the hatching alone carries the meaning now.

### v1.10.7

**v1.10.7 (2026-09-02) - a crash that had been in the firmware for months, and the Tab5's own panels on the web.** ⭐⭐ **THE FT8 REBOOT WAS OUR OWN LEFTOVER R&D CODE**: `components/ft8_lib/ft8/decode.c` still carried Stage-1 weak-signal instrumentation calling `fopen("stage1_diag.csv")` from `diag_log_candidate()` **once per candidate, up to 140 per slot, every slot** - a relative path on a device with no working directory, so it never succeeded and every candidate tried again. newlib allocates a FILE and creates a LOCK before it can fail, and `lock_init_generic` **abort()s** when that mutex cannot be made; the heap either side read `int free=10KB (min=0KB lblk=2KB LOW!)`. Now behind `FT8_STAGE1_DIAG` (default 0). ⚠ CLAUDE.md had recorded that work as *"NOT wired into device firmware"* - **false, and corrected in place**: **host-only is a property of the BUILD, not of the intention.** ⭐ **FOUND BY A CAPTURE THAT WAS ALREADY RUNNING, after two wrong turns of mine that both blamed the code I had just touched** ("the task that crashed is the task I just touched"); the operator's *"the capture needs always to start as the FIRST thing buddy - this is the 3rd or more time"* is why. **The flash procedure changed with it**: `--after no_reset`, then start the capture with `-Reset` so it owns the port before the boot header, then **verify the file is growing** - CLAUDE.md rules 7, 4 and 10, all of which existed and none of which I was using. **#307 static IP NEVER WORKED**: `esp_netif_str_to_ip4()` returns `esp_err_t`, so `if (fn(...))` read `ESP_OK`(0) as failure and every address was rejected. **WSPR**: TX forced OFF on page entry (a beacon must not resume because of how it was left); the duty-cycle roll is taken **IN ADVANCE** so the button can count down to a REAL burst instead of to a coin toss that usually loses; "Allow transmitting" deleted from the drawer and the web form (it set the same `wspr_tx_en` as the TX button and never refreshed - the #291 class); the PA guard's restore now runs at **CAT link-up** too, because a power cut is not leaving the page (Roy KI0ER left a session overnight and worked FT8 at ~1 W all morning) **and it VERIFIES the radio is still at the reduced voltage before writing** - which answers Michael KZ4LY's two-radio point better than an identity would, and there IS no identity (no CAT serial, and **`iSerialNumber 0`** in the USB descriptor - measured). **#312 FT8 preset list** served the FT8 table as FT4 (`#ifndef` on a symbol defined as 0), which is Steve KX7R's "the dropdown switches me to FT4"; the web now has FT8/FT4 optgroups and reads the mode from `ft8.proto` rather than scanning the TX status TEXT. **The sticky QSO timeout expires after 20 s** - it is not IDLE, so it blocked the automatic pickers. **Web**: MODE heading, the E/O occupancy strip and slot clock on FT8, and the whole WSPR left pane (best DX, stations-per-cycle, wsprnet) - all from the SAME accessors the Tab5 reads. **`tools/check_webui.py`** checks the CSS as well as the JS, mutation-tested, after a stacked-selector edit discarded the ENTIRE stylesheet and shipped. ⛔ **"Fill the screen at x1" (Dave KX3DX) was built and REMOVED on sight** - it IS the rejected clamp, and *an option is not free merely because it defaults to off*; tombstone in `ui.c`. NOT VERIFIED: nothing on the air, Roy's power-cut restore needs a real interruption, and the two-radio case needs two radios.

### v1.10.5

**v1.10.5 (2026-09-01) - the display holds still while the VFO moves over it, and a quarter of the x1 view stops lying.** ⭐ **THE STILL DISPLAY (#298)**: `s_still_view` (NVS `still_view`, default ON) plus `still_view_follow_dial()` in `ui.c`. The feature is essentially DELETING `recompute_zoom_pan()`'s auto-recentre on every tune and clamping instead - the code already kept `s_pan_offset_bins` and already drew an arbitrary window. ⛔ **x1 CANNOT be still and the UI must not pretend otherwise**: play is `SR - span`, which at x1 is exactly zero, so `sv_effective()` falls back to the dial-centred view. Clamping into the capture window was tried first and the operator's report was *"we are back to fixed vfo and panning spec/wf"*. ⭐ **The re-framing policy is stated in PASSBAND WIDTHS, not fractions of the view** - trigger when the passband edge reaches the screen edge, push at most one BW further, land the opposite edge on the opposite screen edge. Three tunable percentages (SV_EDGE/SV_PUSHMAX/SV_LAND) and their static assert are DELETED: they were one abstraction away from what the operator does, a bench session was lost tuning them by feel, and a landing value I offered sat inside the opposite trigger band and thrashed the display. The BW cancels, so a page happens every SPAN of tuning whatever filter is in use. ⛔ **Every overlay must read `ui_get_pan_offset_hz()`** - they each re-derived pan from `s_pan_offset_bins`, which is rounded to 46.875 Hz, so they moved in bin-sized jumps over a smoothly-moving trace. **#297**: at x1 the column map wrapped `dial-36..-24 kHz` into the right-hand 320 px and the axis LABELLED it `dial+12..+24`, so tapping there tuned ~48 kHz away; that region is hatched and inert on both screens. **The groups.io batch**: a band change now ends the QSO (`ft8_band_change_stand_down()`, and `apply_freq_preset()` needed it too - a within-band FT8->FT4 move cannot be seen by `topbar_reconcile_cb`'s band-string check), the WSPR TX button moved clear of `EDGE_SWIPE_ZONE_PX`, WSPR spots carry the dial they were HEARD on (carried with the decode job, because hopping retunes before a decode finishes), a WSPR TX cycle marks the carpet, the web FT8 preset dropdown (`/api/status?presets=1`, on request only), LoTW reports the SERVER's verdict rather than our count of what we sent, and static IP. ⛔ **Static IP boot-looped the device** - `settings_load_all()` on `sys_evt`'s 2808-byte stack, the FOURTH instance of that bug class and the THIRD in `wifi.c`; see "Task stacks on this board are TINY". NOT VERIFIED: static IP has been exercised by nobody (testing passed to Randy N4OPI), and nothing in this release has been on the air.

### v1.10.0

**v1.10.0 (2026-08-28) — WSPR launched, TX made live, and the Basic/Advanced split became per SECTION.** **WSPR is a third page** (`UI_MODE_WSPR = 3`, swipe cycles Panadapter -> FT8/FT4 -> WSPR), `wspr_en` defaults ON, the seven-tap unlock is no longer the only way in. ⭐⭐ **`WSPR_TX_SEND_LIVE` was 0 in EVERY COMMITTED BUILD** - TX ran its full timing and CAT sequence and sent ZERO BYTES. Harmless while the page was dark; a lie the moment there is a TX switch anyone can reach. The "ON THE AIR - 50 spots worldwide" commit was built with the flag flipped LOCALLY while the committed source stayed at 0, so the evidence and the default disagreed for weeks. **Generalise it: a ship-dark gate is a second source of truth about whether a feature runs, and it must be checked at the moment the gate comes off, not trusted from the last hardware run.** ⭐ **`/api/cmd {"action":"wspr_tx"}` accepted `call` and `grid` in the body** - an arbitrary callsign on the air from any browser on the LAN. Locked to stored settings only (callsign, grid AND declared power); the empty-string case is refused explicitly, since `wspr_tx_build_request()` only checked for NULL. **Duty cycle and band hopping moved off the page into a drawer group** (they are decisions made once per session, not controls reached while spots arrive); **band hopping has NO on/off switch** because the picker already stores `hop_en = popcount(mask) > 1` - a second control could disagree with it. Declared power dropdown, wsprnet publish, and the **Tab5 now wakes on the page it was left on** (WSPR included, gated on `wspr_feature_enabled()`), so a station left beaconing resumes by itself. **Basic/Advanced (#268 #272):** EXPERT -> ADVANCED, one centred word; membership is per SECTION via two 64-bit masks edited from a **Tab5 config** button beside Save in the web Settings window (`GET/POST /api/drawer_map`). ⛔ **A stored mask cannot express a section that did not exist when it was saved** - the four WSPR sections were absent from the operator's saved layout and absent reads identically to "unticked", so they appeared in NEITHER view; a THIRD mask records which sections were KNOWN at save time, which is the only way to tell "unticked" from "newer than this layout". Generalise it to every future setting. Default Basic is the operator's own OPERATING set - that is the answer to "what is Basic FOR?": not a beginner mode. **Gyula HA3HZ's two field reports:** a recently-worked 30-minute grace the automatic pickers honour regardless of the filter checkbox (`main/ft8_recent.c`, host-tested, 6/6 mutations caught) - the decode list greyed a worked callsign while the engine ignored it unless a filter was ticked, so screen and machine disagreed; and FREQ BUSY graded by SNR and suppressed mid-exchange, where the tone is deliberately locked to the partner. **Docs:** `docs/mkdocs/guide/wspr.md`, PDF chapter 9 - and **the Radio menus chapter had a TOC line but NO BODY in the printable guide since v1.8.4**, because the PDF builder injects a guide file only where README carries a matching `## Title` and README had neither `## WSPR` nor `## Radio menus`. `check_docs.py` cannot see this: it reads the BUILDER's chapter list, not README. Both anchors added; the guide went 107 -> 116 pages. NOT VERIFIED: the web Tab5 config table has never been rendered by a human, the new WSPR drawer sections have not been eyeballed on screen, mid-exchange FREQ BUSY suppression needs a live QSO, and nothing has been transmitted on WSPR since the flag was flipped.

### v1.9.6

**v1.9.6 (2026-08-26)** - POTA/SOTA logging put right (`STATION_CALLSIGN`, P2P/S2S references editable after the fact, FT4 as `MODE=MFSK`+`SUBMODE=FT4`), the mouse wheel tunes, and the phone bottom-bar menus work again; quirk sections above carry the detail.

### v1.9.5

**v1.9.5 (2026-08-25) — a fast-follow patch: two ADIF bugs, one costing real POTA credit, one able to corrupt the log on damaged storage.** **Activation double-count** (Eric, GitHub issue): `adif_log_count_activation()` counted every logged record toward POTA's 10/SOTA's 4 minimum with no dedup by callsign — the ONE function both the Tab5's Activation modal and the web pill read, so both screens overclaimed together. Working KO4JON twice made the device say "10 contacts, activated" while POTA.app credited 9 and rejected it — three parks lost in one outing. Fixed: dedup by callsign alone (not band/mode — the conservative direction, can only ever undercount relative to POTA, never overclaim). **Single-record delete was unsafe, and this bench proved why the hard way.** `adif_log_delete_record()` never checked whether its temp-file rewrite actually succeeded before deleting the original and renaming the (possibly incomplete) temp over it — unlike the QSO-append path in the same file, which already has the `ferror`/`fflush`/`fsync` pattern. Reported as "the delete UI runs through its motion but the record is still there." Every early-return in the function was previously silent; added logging pinned it to `fopen(qso.tmp,"w")` → `ENOSPC` (errno 28) on a partition showing 701KB/934KB used while its real files (qso.adi+diag.0.log+LoTW cert/key) totalled ~170KB — the ~530KB gap plus a directory entry that couldn't `stat()` was orphaned SPIFFS index blocks. `esp_spiffs_check()` reported ESP_OK but reclaimed nothing; `esp_spiffs_gc()` then proved why (`SPIFFS_gc failed`, 0 bytes freed) — a genuinely unrecoverable page, confirmed by a full format + boot-time self-test (write 2, delete 1, verify count: PASS, hardware-verified via a proper `-Reset` capture after two rounds of passive captures missed the first-boot lines entirely). Fixed: the delete path now verifies the rewrite before committing it and toasts on failure instead of lying by omission; `check()`+`gc()` now run once at `adif_log_init()` mount so a merely-fragmented card (a real field unit's long-uptime diag log, not just this bench's dead one) self-heals before anything opens, and the delete path retries once through the same repair live. ⚠ **This bench's own corruption was NOT repairable — only a full format recovered it**, which wipes the ADIF log, diag log, and LoTW cert/private key. That is a one-time hardware-specific recovery I performed manually, NOT an automatic or user-facing action this release ships — the 51-QSO log that was on this bench before is gone (backup attempted over WiFi first; the link was unreachable at the time, a lesson in itself — always confirm the backup landed before a destructive step, not just attempt it).

### v1.9.4

**v1.9.4 (2026-08-25) — the FT8-specific settings got their own home on both screens, and two more field reports landed clean.** **FT8 Options** (Roy KI0ER): Tab5's `Filter` button renamed `Options` — the modal it opens already held real behaviour toggles (Auto-work pileup, grey-listing), not just filters. Web UI (`index.html`) gets the equivalent for real: `FT8_OPTS_GROUPS = ["CQ messages", "FT8 filters"]`, `setBuildForm(cfg, ft8Opts)` renders either the general Settings modal (these two groups excluded) or the new Options panel (only these two), behind a button shown only in FT8 mode next to TX tone. Entry point shows a **count**, not a colour (`ft8OptsSummarize()` — Dirk DK7CVD's "more granular" refined against Roy's objection that a binary colour reads "always on" for anyone running filters permanently) with a hover tooltip naming what's active; inside, an active checkbox gets `border-left:3px solid var(--accent)` via `#set-body div:has(> input:checked)` alongside its own tick (Don N2VGU — colour is never the only channel). **TX tone picker no longer goes stale**: `toneOpen()` fetched `/api/tone` once, on open, with nothing after — `toneRefresh()` now re-polls every 3 s (`setInterval` in `toneOpen()`, cleared in the new `toneClose()`), never touching the operator's own in-progress `toneSel`/`toneHold`. **Web portrait phones fixed** (Randy N4OPI, iPhone Safari): `#top`/`#bot` had `overflow:hidden` and a `max-width:600px` media query that outright `display:none`'d `#top-right` — not clipping, deleting. Now `overflow-x:auto` (same pattern as the decode-list table) plus the narrow-width rule no longer hides anything; a `@media (orientation: portrait)` fallback lets the page itself scroll vertically too. **Battery text simplified**: voltage dropped from both the Tab5 (`status.c`, was `%d%% (%d.%dV)`) and the web (`index.html`'s `.mv` render) — nobody needs the raw cell voltage. New `status_charge_limit_active()` accessor feeds a `"limit"` bool into `/api/status`'s battery object so both screens show `(limit)` once Battery Care's cap trips, instead of reading identical to "not charging for some other reason" (Don N2VGU). **Keyboard hot-plug, three iterations, on real hardware each time**: (1) `tab5_keyboard_init()` used to probe once at boot and tear the I2C bus down on failure — a keyboard snapped on later was invisible for the session; replaced with one persistent `kb_task` that retries every 2 s while absent and detects a genuine detach (5 consecutive failed polls, ~250 ms) so unplug/replug keeps typing working, verified live in the serial log (`no longer answering - treating as detached` at 27.1 s → `Tab5 keyboard detected` at 33.2 s). (2) First LED attempt was a battery-status readout on both RGB LEDs (RGB_MODE=custom) — reverted, the operator's call: LEDs run far brighter than a status glyph needs and the Tab5 screen already shows battery. (3) Second attempt was a plain green "active" left LED — also wrong: reported still showing stock purple/green depending on attach timing after a detach+reattach, because the one-shot claim never re-asserted custom mode. Landed on: both LEDs forced to (0,0,0) via `leds_off()`, reasserted on **every** `claim_keyboard()` call including reattach — the keyboard is equally functional regardless of when it was attached, so a light distinguishing "how" has nothing left to say. Along the way, disproved this file's own earlier assumption that stock "binding" mode (RGB_MODE=0) already handled attach/active correctly for free — measured on hardware it showed purple on a hot attach and green on a boot attach, a richer state machine than the simple pair assumed. **Flasher LF fix**: `flash.command` shipped with CRLF despite `.gitattributes` declaring `eol=lf` — a working-tree copy had drifted (root cause not fully isolated), caught by a user on Fedora rather than by us (Michael K Johnson KZ4LY). `make_flasher_zip.ps1` now strips CR from every `.command` file unconditionally at packaging time. **Repo-wide LF policy** added alongside it (`eol=lf` for `.c/.h/.html/.md/.py/.json/.yml`, matching the `.command`/`.sh` precedent) after the same drift turned up in 84+ other tracked files, unrelated to tonight's edits (confirmed: the one file rewritten from scratch this session, `tab5_keyboard.c`, stayed clean LF throughout; the drifted files were already CRLF before being touched). `git add --renormalize .` found 59 more beyond the extension-based sweep (mostly `test/wav_reference/*.txt`); every file byte-verified EOL-only before inclusion, zero functional change, binary size matched the pre-change baseline on rebuild. NOT VERIFIED: the web-side `(limit)` battery indicator and the web Options-panel tooltip (built, not yet seen by the operator on a live phone/browser).

### v1.9.3

**v1.9.3 (2026-08-23) — updating became one decision, and the crash at 100% was memory all along.** **#239 the whole OTA flow reworked**: quiet background download (`ota_autodl`, default ON, opt-out - 3.3 MB is not free on a POTA hotspot), a centred `ui/ota_modal.c` with named buttons that re-reads live state every 500 ms, and a bar that ANNOUNCES instead of negotiating - breathing while it waits, quiet after Later. **The 700 ms long-press is DELETED**: it existed only so a stray brush could not start a download, and a press that merely opens a dismissible window needs no such defence, so #237 dissolved rather than being reworded. **Band plan gets a 50 px invisible catcher** (22 px was "super difficult to land on"; tap-to-tune gives up the same 50 px, which a 370 px waterfall can spare). ⭐ **The watchdog at 100% was NEVER scheduling** - the verify is 894 ms with the FFT running vs 890 ms quiesced, and three theories died on that. `size`→`size-components`→`nm` named `s_toc` (9,472 B) and `s_pub` (4,608 B) in four minutes; `EXT_RAM_BSS_ATTR` recovered **14,084 B**, min internal free 2,519 → 10,067, and a controlled A/B (same mode, same audio, ~300 s, one variable) went from 4 failures to 2 clean completions at 304 s and 328 s. **The OTA task stack is static and right-sized** (measured 3,216 used of 8,192 → static 6,144), so "Could not start the update task" is impossible by construction. **An audio-ring drain bug affecting EVERY upload** since the flag was written: 1024 pairs per 50 ms against ~48,000/s produced. Plus **TXCQ ANY/EVEN/ODD on the web FT8 page** (Randy N4OPI, one shared state with the Tab5 button) and **SSB snap 250 → 500 Hz** (Dave KX3DX - he asked for 1 kHz, but a 1 kHz grid cannot reach the 0.5 kHz strays he named). New dev actions `verify_test`, `ota_reset`, and `yield_ms`/`pause_feeds` on `ota_install` - built because each hypothesis was costing a 6-minute download to test a 2-second operation. NOT VERIFIED: the SSB snap (needs USB/LSB on a radio), and **#244 the arrow is a compromise** - the chevron reads as ">" and is too heavy, U+2192 is tofu in this font, ASCII "->" renders but the hyphen and ">" do not share a vertical centre.

### v1.8.5

**v1.8.5 (2026-08-17) — mostly the six items users had ALREADY been told were fixed, which were post-v1.8.4 commits, plus two found on the bench.** **Radio menus:** cursor drawn (it was tracked and never rendered), **separate BS/DEL** (0x08 and 0x7F - the manual does not say which the radio wants, so both ship and Randy was asked), the blank-screen nudge **bounded to 8 s after open** so "Exit terminal" stops re-opening the session, the **menu path on screen** when there is no second port, and `find_selected_row()` now discriminates on the **box border** instead of skipping rows 0-1 - which was right for the main menu and wrong three boxes deep, where a submenu's title sits on row 2 (it never bit because the exit walk sends Ctrl-Q three times before looking, i.e. correct by accident). **#173 false `UTC(GPS)`** - we were measuring our own time push; see the quirk section, and note it also STOPPED us maintaining the clock of the only radio with no other source. **#165 CW offset re-read every 5 s in CW** - it was read once at link-up and never again, so Roy KI0ER's tap-to-tune was ~30 Hz off and he transmitted off frequency. **#167** a CQ answered with a report gets `R<report>` (the MANUAL path was always right - second of three manual-right/automatic-wrong instances, #172 is the third and is deliberately not bodged). **#170** dated Today-only ADIF export. **#166** web TX banner was a 99 px panel holding 406 px. New dev actions `{"action":"time_redetect"}`; `/api/term` reports `cur_row`/`cur_col`. NOT VERIFIED: the menu path has not been SEEN (needs a radio with the 2nd port disabled), Gyula's banner is verified by browser measurement not against his screenshot, and Roy's CW **residual** is unsettled - one stale value cannot produce 30/40/140, so either he rebooted between tests or his own `if_cal_hz` trim adds a constant; he was asked to retest rather than have three hand-read points fitted. ⚠ Still open from v1.8.4: **#161** fields over two digits / in a table do not increment (question sent to QRP Labs, NOT guessed), **#118** phantom CW, core 0 at 0-5% idle.

### v1.8.4

**v1.8.4 (2026-08-16) — the radio's own menus on the Tab5** (#147: 80x24 terminal on the radio's SECOND serial port, **interface 5** because audio occupies 2-4; closing walks the radio's own "Exit terminal" by READING THE SCREEN; `util/ansi_term.c` host-tested against the real bytes at all 287 split points), auto-answer stand-downs (#142-145), TX offset honoured mid-QSO (#151), spur Erase offered first (#157, -78% vs -28%), USB mouse read from its report descriptor (#152), esp_hosted TX no longer reboots the P4 (#131), and **standing patch #6** `apply_cdc_acm_close_tolerant.ps1`.

### v1.8.3

**v1.8.3 (2026-08-14) — a field-report release; every fix in it was reported by a user.** **QRZ/eQSL credentials can be re-entered** (Brian WA6JFK): the prompt only fired when nothing was stored, so a mistyped key was unreachable from the page — visible `Change ...` rows now, and the config export/import is the answer for anyone on an older build. **dBm gridlines derived from the dB range** (`util/db_gridlines.c` + host harness; the mutation run found a real `max_n` overrun case no test reached). **Adaptive floor slider REMOVED from the drawer** — the reflow rule bit here, section height and `y +=` must move together. **Passband overlay corrected to the radio's real digital filter, 150-3200** — and `FW;` reports a TOP EDGE, not a width, in DiGi (pixel-measured on `/ss.bmp`). **RF gain read-back repaints when the answer lands** — my first version counted its timeout from drawer open and was FALSIFIED on hardware, since CAT link-up is ~17 s after boot; it now runs only while `cat_is_ready()` and says "radio not connected" rather than a misleading "reading...". **Zoom FIR 31 -> 63 taps** for the dark zoomed edges — measured 1.95-2.02 ms/window at x2 (9.2% of the 21.3 ms budget), and an A/B against x1 proved it lands on core 1, NOT on the pegged core 0. **Out-of-band band strip is now a centre-detented coarse tuner.** **Browser decode list gained KM/BRG** (Tony Abbey), computed on the device so the two screens cannot disagree. New dev action `{"action":"drawer","scroll_y":N}`. NOT VERIFIED: nothing in this release — the operator tested each item on hardware before the replies went out. ⚠ Two things noticed and NOT explained: **core 0 sits at 0-5% idle in panadapter mode** (CLAUDE.md records ~14-35% historically; not caused by the FIR, proven by A/B), and **`FRAME-MISALIGN` has still never fired**, so #118's mirror-image hypothesis remains unconfirmed under load.

### v1.8.2

**v1.8.2 (2026-08-13) — the radio's own spurs, and a POTA clock that stopped being stolen.** All from one day of field reports. **Spur suppression** (`dsp/spur_map.c`, opt-in, DEFAULT OFF): the QMX makes its own comb, +38.6 dB at 14.074 with the BNC open, and a spur's offset moves at **16-50x the dial** — so a 25 Hz nudge is a physical detector, not a guess. Two modes (subtract the measured power, ~12-17 dB and cannot hide a real signal; or interpolate the bins away, +38.6 -> +10 dB but hides anything sharing them while the dial is still), cached per frequency, teal marks on the separator under the frequency labels. Full quirk section above — **the ceiling is the spur's own 0.5 dB wobble**, and the ± pair asymmetry is NOT proven to be I/Q imbalance. **A GPS-less QMX no longer overwrites a trusted clock** (`time_sync.c`): the old guard was "SNTP is fresh" and offline SNTP is NEVER fresh, so it could not help the one case that needed it — Don WB0LQW arrived at a POTA site, switched the radio on, and its power-on 00:00 replaced his RTC. Bench-verified by forcing the offline branch (`TIMESYNC_FORCE_OFFLINE_TEST`, ships 0). **RIT long-press parks and restores the offset** (Roy KI0ER) — a parked offset keeps the pill visible, or it would be invisible AND unreachable. **RIT offset printed on the waterfall** + **band strip reads "Out of band"** instead of vanishing (Samuel W7STF). **The CQ failure path no longer blames the callsign** for any unbuildable message (Don WB0LQW) — and its new `build_request(CQ '%s') failed` log line is what SOLVED the underlying fault the next day: a **doubled space** in the stored preset (see the message-hygiene quirk below). **`usb_replug` no longer power-cycles a wedged radio**: the zombie branch fired on the #74 radio-side wedge (num_devices is non-zero after a failed enum) and cut VBUS for nothing, which the operator saw as his QMX being switched off. NOT VERIFIED: the replug gate (only fires when the radio wedges) and the parked-RIT-with-pill-hidden case.

### v1.8.1

**v1.8.1 (2026-08-12) — the fixes from the first day of v1.8.0 in the field.** Tap-to-tune worked only in a window near the centre of the spectrum: the top-bar hit zones were made shallower on 2026-08-05 and the tune check kept the old flat `y < 200`, leaving a strip owned by nobody (see the pointer-colour quirk above — the deadzone is DELETED, not re-derived, and must not come back). **CW centre** is the radio's real 500-950 Hz on a 25 Hz grid and is now SEEDED FROM THE RADIO at link-up, because our boot-time push ran ~13 s before CAT exists and never arrived. **CW transmit offset** restores VFO B before dropping split and confirms simplex by read-back; the QMX's dual-VFO DISPLAY is not clearable over CAT and `MU;` must not be used for it (it drops `Q9`). **RF/AF gain** read-backs are queued by the poll task's write branch, not the requester, because the loop services queries first. **Settable seconds** (hold SS, release on the minute) — never performed by a human. **Show RIT button** setting, default on, with an engaged offset always visible. Web spot labels only claim ~400 Hz around their own frequency. `settings_post_handler` reads the whole body. ⚠ **BLE mouse decoding REVERTED** — the real fault is that the Report Map was truncated to ATT_MTU-1 (22) bytes without a long read, but the rewrite stalled the subscription walk (continued from inside a GATT completion callback) and had to be pulled; `2b3b4b4` holds it for the redo, which must drive the walk off a timer and never make subscription depend on it. NOT VERIFIED: the seconds gesture, and Samuel W7STF's mouse.

### v1.5.0

**v1.5.0 (2026-08-06) — the manual answers questions now, instead of being a manual.** Context-sensitive help, Layers 1-3 (`ui/help_topics.c` table -> page+heading; `reader_view_open_help()`; the drawer's User Manual button lands on the panadapter / FT8-RX / FT8-TX chapter per live state; the IQ banner and QMX-wait prompt are tappable) plus the **"Need guidance?"** triage panel (`ui/help_triage.c`, symptom rows in the first person, ranked from `cat_is_ready` / IQ flag / `ft8_screen_active_count()` / `panadapter_wifi_is_enabled()`). THREE RULES that must not be broken: the device RANKS and the operator CHOOSES (never auto-navigate on inference); every row must make sense on the screen that offers it; the wording is a promise the anchor has to keep (the packer catches a heading that is GONE, not the wrong heading for the question). `tools/pack_manual.py` fails the build on a rotted deep link and `mkdocs_reader_export.py` now RAISES on a packer failure (it used to warn - which would have shipped a stale `manual.bin` silently). **Manual read STRAIGHT FROM THE BLOB**: the "Could not cache the page" reports were `/spiffs` full (`0 of 12031 bytes`), not a missing page - one `else` covered both and blamed the wrong one; the flash round-trip is deleted (v1.5.0 also retired its four leftover strings - "Downloading...", the offline/cached-copy fallback, the cache-failure message and the long-hold "re-download" toast - all of which described a network fetch that no longer exists). Glyph folding completed (43 codepoints inventoried; `add_label()` set text RAW so headings/quotes bypassed the fold, and Block Elements U+2580-259F were absent entirely - **U+2591 appears 128 times**, so the waterfall sketches were VANISHING, not tofu; link/image label text was copied byte-for-byte in all four walkers). Four overlay/touch faults from one screenshot (FT8 drawer reflow read a hardcoded `y`; the Reader's Back/Exit/Contents lost every touch to the top-bar hit zones - screen children foregrounded above the overlay, and LVGL hit-tests children in reverse creation order without considering siblings; edge strips + breathing grips + the separate `s_burger_btn` are now HIDDEN while a help overlay is up, re-asserted every second; the QMX-wait keepalive stands down for the drawer and panel). **No transition animations on this display** - ~13 fps means 220 ms is three frames, so the Reader slide was two discrete snapshots, not motion; Back is hidden when there is nothing to go back to and Exit slides into its place. **Web Call CQ** (Dennis WN4FLA): `/api/cmd {"action":"cq_start"}` -> `ft8_screen_view_request_cq()` sets a flag drained by the 1 Hz LVGL timer (the QSO machine belongs to that task) and CONSUMED even when FT8 is not up, so a stale request cannot fire minutes later; shares `start_cq_run()` with the Tab5 button so preset/tone/parity cannot drift. **Decode-list pinning** (Don WB0LQW): new top tier in `cmp_cq_then_snr()` above addressed-to-us, matched on the ROW'S CALLSIGN via `ft8_qso_get_pinned_call()` (covers both the engine target and a `MANUAL_TARGET_TTL_S`-bounded hand-typed reply); `s_pin_call` is read ONCE per `rebuild_list()`, never inside the comparator. NOT on-air verified: the pin firing (needs a real QSO; a change-detected log line reports engage/release), the web Call CQ final key-down, and the panel's row wording against how operators describe faults. STILL OPEN: **Layer 4**, the A-Z index - the panel's button says "Open the manual" precisely because it does not exist yet; rename it when it lands. Full writeup `docs/version-history.md` v1.5.0.

### v1.4.0

**v1.4.0 (2026-08-05) — live spots + three instability causes root-caused** (never written up in this cell; see `docs/version-history.md` and memory `project_v140_release`): POTA/RBN spot lane on the spectrum (`net/spots.c`, `net/rbn.c`, `ui/spots_lane.c`), **all device HTTPS was dead** (hardware AES could not get DMA descriptors → software AES/GCM/SHA, memory `project_tls_dma_software_crypto`), **TODO #65 root-caused to our OWN `.bss`** (`size` → `size-components` → `nm`; 52 KB moved to PSRAM, `MALLOC_CAP_DMA` 311 B → 41 KB with WiFi up, memory `project_internal_bss_root_cause`), and the **dead-UAC-handle core-0 spin** that blocked re-enumeration (memory `project_uac_deadhandle_core0_spin`).

### v1.3.6

**v1.3.6 (2026-08-03) — the USB reconnect saga solved + Dennis's crash fixed + WiFi scan away from home.** Pure fixes release, cut from a REBUILT main (reset to v1.3.5 + 24 cherry-picked non-CW commits — the in-progress CW page lives on `feat/cw-page`, see memory `project_cw_page`). **USB (TODO #74/#75)**: zombie-device wedge root-fixed (UAC fork patch #4 — forced teardown on dead device) + capped auto-replug backstop (`util/usb_replug.c`, VBUS-first ordering, detector never touches a connecting QMX) + IDF patch #5 (`apply_hub_recover_tolerant.ps1`); QMX-side descriptor wedge (**precisely: an EMPTY DATA STAGE, not a short descriptor** — the log's "Unexpected (8) ... expected 16" counts ESP-IDF's own 8-byte setup packet in both figures, so actual=8 means setup + **zero** descriptor bytes returned for `GET_DESCRIPTOR(DEVICE, wLength=8)` at address 0, stage `CHECK_SHORT_DEV_DESC`; `enum.c:353` sets `expect = sizeof(usb_setup_packet_t) + ENUM_SHORT_DESC_REQ_LEN` = 8+8. The original "8 of 16 descriptor bytes" phrasing — including in the report sent to Hans — was misleading. Note `util/usb_replug.c` can produce the SAME log line benignly when our own VBUS cut kills a descriptor request mid-flight; the field wedge differs in that it persists indefinitely with no VBUS manipulation. Reproduced 1_03_002+1_04_004) detected via diag-log ENUM tally → "power-cycle the QMX" toast. **Dennis WN4FLA's crash FIXED** (`ft8_test.c` per-instance worker_ctx_t; teardown waits ordered; spawn gated on decode-task-alive — bench-repro'd from his recipe, torture-verified). **WiFi scan-while-unreachable fixed** (scan-hold + harvest-before-reconnect + backoff-wake + auto-retry; `esp_wifi_connect()` FLUSHES scan results — never connect between SCAN_DONE and get_ap_records). **Web FT8 TX-status banner** (`/api/status` ft8:{st,text}; tab-title red dot). **Diag(saved) serves the flash pair always** (SD preference served empty/stale files). NOT on-air verified: everything carried from v1.3.5.

### v1.3.5

**v1.3.5 (2026-07-31) — managing the log, pacing the CQ, and a way out of the wait.** All of Don WB0LQW's three groups.io asks plus Roy KI0ER's same-week bug. **CQ auto-stop** (`cq_max_calls`, NVS `cq_max`, config `[cq] stop_after`, DIRTY bit 66): top-right "CQ stop" cycle button in the CQ preset editor (never/1-5/10, **commits on tap** — deliberately outside Save/Cancel AND outside the FD lock); engine counts completed bursts in `on_tx_complete`, `rearm_current()` is the single choke point that stops at the limit, advance()'s CQ no-answer path ends the session to IDLE **one listening slot later** (an answer to the final call still starts a QSO); count resets on every fresh CQ sequence incl. all resume paths; TX status shows "call 2 of 4". **Web View/edit-log viewer** (QSO Logs menu): parses `/api/adif` client-side (no listing endpoint), sortable column headers, per-row delete via new `POST /api/adif/delete?idx&call` — **idx AND call must both match or 409**, so a stale browser view can never delete the wrong record; Delete-all behind a typed-DELETE prompt. **Tab5 Delete-all** in the ADIF viewer (bottom strip beside Close, two-tap arm "ALL N?"). **Latent bug fixed**: `adif_log_clear()` never reset the QRZ/eQSL/LoTW upload cursors — post-clear QSOs would silently never upload (unreachable until now: the clear endpoint existed since v0.16.0 with NO web button). **Busy-hold escape** (Roy KI0ER): the v1.3.3 hold disarms TX, which dropped the status label into the dim passthrough branch with no tap action — operator locked into the wait; new label branch for "session alive, TX idle" shows TAP TO CANCEL in ARMED-amber + matching abort branch in `tx_indicator_tap_cb` (**WAIT_DONE deliberately excluded** — final fired, log pending; an abort there loses the entry). **Drawer touch fix** (SCROLL_CHAIN_VER cleared on sliders/checkboxes + knob catch 42→98 px, operator-verified). **QMX volume cap 70→50** (Randy round 3: round 2 was measured antenna-OFF). `max_uri_handlers` 28→30. NOT on-air verified: CQ auto-stop pacing, the busy-hold cancel (needs a live band). Full writeup `docs/version-history.md` v1.3.5.

### v1.3.4

**v1.3.4 (2026-07-29) — finishing the QSO, and a TX frequency you control from the main screen.** Same-day field reports on v1.3.3 (Roy KI0ER, Randy N4OPI). **Completed-QSO final re-send + duplicate-log guard** (see the quirk section above - `final_resend_if_still_asked()` runs before anything can start a new contact). **RST `599` placeholder DELETED** - unknown reports are omitted, never fabricated. **Occupancy filtered by slot parity** (`build_tone_occupancy`), union when `TXCQ ANY`/nothing armed. **QMX volume FIELD-VERIFIED working** (Randy N4OPI) and `CAT_AF_GAIN_DB_MAX` 199 -> 40 (usable range is the bottom ~10%). **TX tone is a permanent left-pane button** (was a chip that hid itself when nothing ran) with a **live mini occupancy strip** under the slot countdown; **TX Hold** (WSJT-X "Hold Tx Freq") persists tone+flag; parity is ONE cycling `TXCQ ANY/EVEN/ODD` button; `Active: N` removed. Picker: white=ours, pink=partner, drag stays light grey (operator's call). **Bottom bar: `-NN dBm` -> WiFi fan icon** (`ui_wifi_fan_*` in `ui/ui_clock.c`), width given to the SSID, IP pinned right, clock stays centred. **Settings dirty set widened past 64 bits** to a 128-bit index array (it was FULL - see the quirk section; `DIRTY_*` are now INDICES, not masks). NOT on-air verified: the re-send budget, the parity map on a real band, and the dB-vs-LCD comparison. Full writeup `docs/version-history.md` v1.3.4.

### v1.3.3

**v1.3.3 (2026-07-29) — TX tone visible + pickable, busy-station hold, QMX volume, LoTW US state/county.** Almost all Roy KI0ER field feedback. **TX tone** now on the TX status line (ARMED + ACTIVE) and changeable via a `TX nnnn Hz` chip → `ui/ft8_tone_modal.c`: live occupancy strip over 200-2800 Hz from `ft8_tx_get_tone_occupancy()` (the SAME bitmask the automatic picker uses, extracted rather than duplicated), touch-and-drag pick, ±50, Find clear slot, verdict in words as well as colour. `ft8_qso_set_tx_tone_hz()` refuses while ACTIVE and preserves parity. **NO numeric entry on purpose** — 50 Hz grid; a freq-pad Hz mode was built and reverted (shared `ui.c` risk for zero reach). **Busy-station hold**: `partner_busy_with()` + gate in `rearm_current()` + `ft8_tx_disarm()` on engage (without the disarm the already-armed burst still fired); a hold does NOT count as a miss, so a popular station is no longer grey-listed — bounded 24 slots. Note the robot picker already couldn't pick a busy station (`is_cq` gate), so the real gap was mid-exchange. **`RRR`** closes a pounce QSO like RR73. **Priority-decode hint FIXED**: `ft8_qso_get_priority_freq()` returned OUR tone, not the partner's — a no-op since v0.18.4; now `s_partner_freq_hz`, seeded at QSO start and refreshed in `scan_for_response()`. **QMX volume** slider (see the `AG` quirk above; dB, matches the radio's LCD, reads back on drawer open, **unverified against a radio**). **LoTW US_STATE/US_COUNTY** + substring success check + cursor-rewind-only-on-cert-change (see the LoTW section). **Decode list cleared** on sim-mode exit and on FT8↔FT4 (`ft8_op_mode_set()` now owns it, guarded on actual change). **Sim fix**: identical re-scheduled messages no longer restart the phantom's reply timer — with Fast pounce OFF (the default) phantoms never replied at all, silently breaking the whole bench-sim workflow. **PSK Reporter field-verified** (6 reporters). Full writeup `docs/version-history.md` v1.3.3.

### v1.3.2

**v1.3.2 (2026-07-26) — PSK Reporter + GRIDSQUARE fix + manual built into the firmware.** **GRIDSQUARE** restored (93106be): the decode table's unguarded `extract_grid_from_text` into `e->last_grid` ran BEFORE the guarded keep-old-grid update, so every post-CQ message (report/RR73/73, none carry a grid) wiped it — `GRIDSQUARE` was missing from ~90% of logged QSOs (John W5JSS: 5 of 60; reproduced 5/34 on the operator's own log, 2/2 after the fix). **PSK Reporter** (`net/pskreporter.c`, default ON): IPFIX/UDP, batched ≥5 min. Two pre-release fixes, both invisible in use because PSK never ACKs — unresolved hashed calls arrive as literal `"..."` and would have been published (guard: needs ≥1 letter + ≥1 digit, `/` allowed, over-long dropped rather than strncpy-truncated into a DIFFERENT call), and an **RFC 7011 §3.3.1 padding violation** (receiver Data Set padded to 4 unconditionally, but its shortest record is 3 octets, so a 3-byte pad was byte-identical to a record of three empty strings; fired iff `len(call)+len(grid)+len(sw) ≡ 2 mod 4` → ~5 of 18 realistic combinations). `pad_data_set()` pads only while the pad stays shorter than the template minimum. Found by decoding the bytes the HARDWARE emits with an independent parser (`test/psk_harness.c`, 9 negative tests incl. a regression vector), not by reading code. **FIELD-VERIFIED 2026-07-27: the collector accepts our datagrams.** `pskreporter.info`'s "Software in use" table lists `QMX Panadapter v1.3.2` with 6 reporters (BD4AHS, KI0ER, VE3OFA, W5JSS, W5NR, W7STF) — so the field combination, the template, and the padding fix are all accepted end-to-end by the real collector, not just by our own parser. FT4 is reported too (`ft8_test.c` sends `"FT4"` when the pool is FT4). Note for future debugging: the first datagram goes out 5–5½ min after boot, so a short trial shows nothing and looks like a failure — and PSK never ACKs, so absence of an entry is the ONLY negative signal available (third-party dashboards like wspr.rocks may not show spots that the collector did accept; W7STF reported "not working" on that basis and was in fact in the reporter list). **Manual built into the binary** (`net/manual_embed.c` + `tools/pack_manual.py`, see the quirk above) — download/SD-mirror/two-stage-save and the green "Save offline" button all DELETED; `reader_net.c` went ~530 → ~110 lines with the reasons recorded at its top. **SD**: WiFi-aware gate (continuous with WiFi off, one boot snapshot with WiFi on), yellow `UI_SD_SNAPSHOT_ONLY` dot state, boot-window mount retries — see the two SD quirks above. **Grey-list** (`ft8_greylist.c`, opt-in) + pileup replies via `ft8_qso_build_manual_reply()` + robot now ticks in the QMX-less sim branch (85487b7, Roy KI0ER). update_check: latest.json before GitHub + retry on transient failure. Full writeup `docs/version-history.md` v1.3.2.

### v1.3.1

**v1.3.1 (2026-07-24) — DT/HZ decode-list columns + UI polish + BSP-info fix.** Decode list gains **DT** (slot-timing offset in s, band-consensus-relative via `ft8_get_last_timing_ms` so on-time reads ~0.0 — a raw display would carry the ~+0.6 s RX-latency bias) and **HZ** (station audio tone) after SNR; country column is 3-letter codes via `dxcc_lookup_alpha3()` (`util/dxcc.c` A3 table keyed on the entity-name strings — keep in step with TBL; `dxcc_lookup()` full names unchanged for ADIF viewer/pileup modal); HZ/KM/BRG values +10 px right (centered under headers). **BSP INFO block** reports the DETECTED panel/touch via new cache-only accessors `bsp_display_panel_name()`/`bsp_touch_controller_name()` (m5stack_tab5.c — never re-probe, second detection probe breaks touch init; reported by Paul VE3PIK, ST7121 units said "ST7123"). **UI**: QMX-wait overlay mode-aware offset (+150 FT8 / centered Panadapter); FT8 left pane uniform grid (right edges at content x=288, 8 px gaps, radius 8; `s_btn_freq_hit` kept in sync with the 288-wide preset box); settings drawer — dropdowns content-width (measured from option text; LV_SIZE_CONTENT collapses an lv_dropdown, hw-observed) + light-grey bg, slider tracks 30→14 px with knob pad 14 + translate_y 8 (same knob size/centre line), Display header removed → "Display brightness: XX%". Full writeup `docs/version-history.md` v1.3.1.

### v1.3.0

**v1.3.0 (2026-07-23) — Roy KI0ER feedback batch: intelligent Transmit + cold-pounce toggle + sim overhaul + mouse + SD file browser.** Headlines: **intelligent Transmit** (tapping a row sends the correct NEXT message WSJT-X-double-click style, `ft8_qso_build_manual_reply()`; manual RR73/73 now LOGS the QSO via `ft8_qso_notify_manual_final()` seeding WAIT_DONE; manual partner tracked via `ft8_qso_note_manual_target()` for amber highlight + pileup exemption; manual Transmit honours Skip-TX1); **reply timing** (`FT8_REPLY_TX_WINDOW_MS` 2500→2800; ARMED requests ride the early-decode cut; `min_scan` clamped to actual fire time in `on_tx_complete()` — the predicted-slot gate was discarding prompt replies); **Fast pounce (early decode) toggle** (`ft8_early_decode` NVS, default ON, drawer row — ⚠ NOT A/B-verified on a live band, released with explicit caveat, operator has no antenna until ~mid-Aug); **pileup/ADIF lockout** (long-press always opens ADIF log; pileup worked-before skip now follows `excl_worked_before` + `DONE_GRACE_TTL_S` just-completed grace; **Auto-work pileup fires from IDLE** too); **reader waits for WiFi** instead of demanding reboot; **sim overhaul** (see the FT8 simulation section — no QMX needed at all now, 6 phantoms, patience/repeats, pre-synthesized instant-landing pending pump, suffix-driven replies, Fast-pounce-aware timing, FT8-reentry clears rows+pileup); **ADIF "Del N test" button** (FREQ==0 records only, hidden otherwise); Filter modal buttons top-right (P4-style) + warning moved; **USB mouse** (`usb_hid_mouse.c`, works mouse-alone only — hub TT missing in IDF, see memory) + **web SD file browser** (`net/filebrowser.c`, `/files`). KNOWN-OPEN: one unreproduced `tlsf_free` double-free reboot ~28 s after boot seen once on the bench. Full writeup `docs/version-history.md` v1.3.0.

### v1.2.0

**v1.2.0 (2026-07-20) — on-device User Manual.** Full tab5.lav.dk docs now read on the Tab5: Settings drawer → **User Manual** opens `ui/reader_view.c` — a full-screen overlay with a markdown-subset renderer (headings/lists/tables/code/quotes; **bold shown as colour** — no bold font; UTF-8 folded to ASCII via a full decoder, box-drawing/arrows/accents/emoji handled; content-hugging code/table boxes). Fetches the SAME source `.md` that builds the site (`net/reader_net.c` → `https://tab5.lav.dk/md/*.md` → `/spiffs/reader.md`), driven by `toc.json` (nav-derived). **Contents** = two newspaper columns split at a section boundary (whole sections per column, no scroll), styled purely by nav `level` (level-0 gold/32, nested white/24, indented), with **drag-to-pick** (highlight bar follows finger, release navigates). Header: **Back** (page history) · **Exit** (leave) · **Contents** · gold H1-sized title (shows "Contents" while the panel is open) · **Save offline** (SD only). Buttons are OVERLAY children (not the header bar) so their `ext_click_area` reaches below the bar — LVGL clips a child's hit area to its parent, which is why in-bar buttons couldn't be tapped from just below. **microSD offline** (`reader_net_save_offline`): mirrors the whole manual to `/sdcard/qmx-panadapter/manual/` under `sd_archive_lock` + WS-pause + `dsp_set_transfer_quiet` (SD-during-WiFi is the wedge-prone combo); read source = WiFi-online, SD-offline. **Update check** (`net/update_check.c`): 6 h GitHub `/releases` poll (pre-releases count) + `latest.json` fallback, semver vs `esp_app_get_description()->version`, banner in the Reader. Site side: `mkdocs_reader_export.py` hook publishes `site/md/**`, `site/md/toc.json`, `site/latest.json` (carried by the normal FTP). Nav is UNCHANGED — left-swipe is still the plain Panadapter↔FT8 toggle; the manual is a drawer destination. **Crash fixed en route**: expanding UTF-8 folds (arrow→"(right)") written IN PLACE overran buffers → heap corruption (`tlsf` store fault); folding is now always into a separate bounded buffer. **Also: FT8 pileup fix (Dirk DK7CVD)** — a worked (or late-answered) station lingered in the pileup; now removed at QSO completion + a worked-before skip in `capture_pileup_callers()` stops a trailing 73/RR73 re-adding them (`ft8_qso.c`). See `docs/version-history.md` v1.2.0.

### v1.1.0

**v1.1.0 (2026-07-19) — FT8 decode collapse (#51) SOLVED + SD station backup.** Headline: the years-old "first FT8 slots decode 60+, then collapse" was USB ISO audio loss at the wire (9 ms pipeline default → 320 ms; ~16 uniq/slot sustained vs 6.3). microSD re-enabled as a full grab-and-go backup (qso.adi/config/LoTW cert+key/README). GPS auto-detect + second-tick phase-lock (~10 ms, no toggle); FT8-derived sync gated offline-only. Band-plan bottom-bar drag (ported from P4), ADIF-viewer crash fix (LVGL pool 256→1024 KB), drawer spacing/slider alignment, LDPC iters 15→30, QRZ count fix. See `docs/version-history.md` v1.1.0.

### v1.0.1

**v1.0.1 (2026-07-17) — pounce TX2 report fix.** When answering a CQ (Skip-TX1 OFF), TX2's `R<rpt>` now carries OUR measured SNR of them (`make_roger(our_rpt)` in `ft8_qso.c` WAIT_RPT), not their report echoed back — field-reported by Steve N0SZ + Jonathan KN6LFB on v1.0.0; the mirror of yesterday's RST_RCVD *logging* fix. Skip-TX1/CQ-run were already correct.

### v1.0.0

**v1.0.0 (2026-07-16) — the 1.0 release, beta label dropped.** All v1.0 gates met. Since v0.21.0 (33 commits): **LoTW upload** (on-device TQ8 signing, guided web setup, live-verified — see the LoTW section above); **display sleep #34** (idle backlight-off, tap-wake swallowed, two-finger double-tap blank); **FT8 exchange batch**: hold-for-decode TX gate + callsign hash table (a4d8564, field-verified on air), RST_RCVD from the partner's numeric roger (51cf92c — R-report is their OWN measurement, NOT an echo), TX-parity row-aging pause + 120 s stale window + our-parity rows hidden during CQ run, **broken-QSO resume** (5-min record, auto + manual — ship-on-faith, watch field reports, `ft8_qso.c` `resume_*`), pileup report-first replies (work-PC branch); **ADIF viewer**: Today/All filter + POTA 10-QSO indicator + single-record delete (upload-cursor-safe); **IDF patch #4** (`apply_hcd_bulk_error_recovery.ps1` — hcd_dwc bulk-error assert → graceful transfer error; re-apply per machine); drawer regroup (setup items top, Antenna-Tune slot closes on 1_03 via dynamic reflow); web bottom-bar menus (QSO Logs/Files/Miscellaneous), WS send cap 400 ms, LoTW WS-pause. Web-audio Phase 1 is CODED but parked on branch `feat/web-audio-phase1` (NOT in v1.0.0 — PSRAM-bus root cause + remaining work in memory `project_web_audio_phase1_parked`).

### v0.20.1

v0.20.1 — **hot-fix: pounce-crash FIXED.** `ft8_qso_start()` declared an ~11 KB `ft8_call_t snap[FT8_CALL_TABLE_SIZE]` on the STACK for the Skip-TX1 scan (added v0.20.0); the compiler reserves that frame at the prologue UNCONDITIONALLY, so it overflowed taskLVGL's ~8 KB stack on EVERY pounce confirm (`pounce_btn_cb`→`ft8_qso_start`, an LVGL callback) → "Stack protection fault" reboot, regardless of the skip_tx1 toggle. Field-reported by Dirk DK7CVD + local serial backtrace (taskLVGL, SP below floor, MEPC→ft8_qso.c:494 prologue). Fixed: heap the snapshot in PSRAM (`ft8_qso.c`, commit 0316866) — same rule ft8_tx.c already follows. Verified on-air (pounce ARMs + transmits with skip_tx1 ON). Bug-class grep-checked: other `ft8_call_t snap[]` arrays are on 64 KB decode/capture tasks (safe), Call CQ has none, ft8_screen_view ones are static. **v0.20.0 as released crashed on pounce → superseded by v0.20.1 (v0.20.0 flasher asset removed from GitHub).**

### v0.20.0

v0.20.0 — **robustness release.** **WiFi permanent-wedge FIXED** (the long-documented esp_hosted/C6 "WiFi dies after N min, reboot-only" — root-caused to the RX_NONE SDIO path giving up on an oversized pending-byte delta (`sdio_get_len_from_slave > ESP_RX_BUFFER_SIZE`) without draining/advancing the counter → livelock → permanent `0x126` RPC timeout; now DRAINS+resyncs and self-heals — vendor patch ships as store/restore `tools/patches/esp_hosted_sdio_drv.c.patched` + `apply_esp_hosted_sdio_recovery.ps1`; hardware-verified recovery, WiFi survived). **Modal-open core-0 freeze FIXED** (the watermark's `transform_rotation` hung taskLVGL on any full-screen invalidate → pre-rotated static A8 image `ui/watermark_img.c`). **FT8 capture anchored to UTC boundary** (`dsp.c` continuous pre-ring + `dsp_ft8_capture_begin(...,backfill)`; late arm no longer discards each slot's opening sync array; `off=` +150→+43 ms; decode-yield gain unconfirmed pending WSJT-X A/B). **CAT poll no longer self-exits** on transient CDC bursts (`cat.c`). **Web UI gated to Panadapter mode / paused in FT8** + `ws_push` pri 5→3 (050c306). **SD → SPI2_HOST** (`m5stack_tab5.c`, off the shared SDMMC/WiFi peripheral, ~120 KB internal freed); **SD auto-archive kept soft-disabled** (`SD_ARCHIVE_DISABLED 1`) — WiFi-safe now but the mount's internal-RAM cost starves FT8 decode (heap largest-block 25→16 KB, `dec` zero-clusters). **LWIP `TCP_SND_BUF` 11520→2880** (internal-DMA-heap headroom). **FT4 soft-disabled** (`FT4_MODE_DISABLED`, ft8_test.h — internal-heap exhaustion/crash; reversible) — **RE-ENABLED 2026-07-13** after the Tier 1 FT8-mode render gate freed core 0 (~70-80% idle in FT8/FT4 mode, was ~14-35%); FT4 hw-verified decoding every slot, 11 slots, no zero-clusters, stft+dec ~2.3s inside the 7.5s slot; internal heap 41KB free / 13KB lblk stable but tight; FT4 TX re-verified same day (real QSOs completed on both FT4 and FT8, S-meter live in both). **FT8 pileup tracker** (`ft8_pileup.c/.h` + `ft8_pileup_modal.c`) + **Skip-TX1** filter option + Filter-modal spacing. **11m/CB band** (cat.c scan, band_from_freq, bandplan, legal_band_edges). **Boot backlight fade-in** + breathing "reboot your QMX" overlay (plain label, no transform_rotation). **Memory** 4 default channels + first-run demo + drag-to-wastebin (opacity fade — transform_scale-to-0 froze LVGL, avoided). **Battery-care charge-limit** (511eca6) + INA226 IR-drop comp (37534fd). **Web UI**: whole-band plan strip + draggable visible-window, split-drag, screenshot popup-composite, freq-keypad drag/10-key, freq-axis + flat-dB-scale fixes. **ADIF viewer** single-pass render (was O(N²)). **Resource monitor** dev-only (hidden POST `/api/cmd {resmon}`, Ctrl+Alt+R web). **FT8 respawn watchdog** (`ft8_task_is_alive`). NOTE: the "Stage 2" FT8 weak-signal residual-decode commits (47dc865…2dcfcee) are **offline test-harness R&D only**; exclude from user-facing notes. ⚠ **BUT "NOT WIRED INTO DEVICE FIRMWARE" WAS FALSE, AND IT COST TWO CRASHES.** This sentence used to say exactly that. `components/ft8_lib/ft8/decode.c` **IS** the firmware's decoder, so the Stage-1 CSV instrumentation inside it shipped and ran: `diag_log_candidate()` is called from three places in `ftx_decode_candidate()`, i.e. once per candidate, up to 140 per FT8 slot, every slot. It `fopen()`s a RELATIVE path on a device with no working directory, so it never succeeded - and newlib allocates a FILE and creates a LOCK before it can fail, with `lock_init_generic` calling `abort()` when that mutex cannot be made. Serial-captured 2026-09-02 twice, `ft8_dec` core 1, at `int free=10KB (min=0KB lblk=2KB LOW!)`. Now behind `FT8_STAGE1_DIAG` (default 0). **Generalise it: "host-only" is a property of the BUILD, not of the intention - if a file is in a component the firmware links, it ships.** Full writeup `docs/version-history.md` v0.20.0. KNOWN (post-release, not blocking): FT8 decode has a benign per-parity STFT-time asymmetry (~1830 vs ~720 ms) from capture/decode core-1 timesharing — monitors are provably symmetric in memory, so it's a scheduling artifact, not a buffer bug; doesn't clearly cost decodes (both parities decode similarly, fits the 15 s window).

### v0.19.5

v0.19.5 — UI-polish + bugfix batch. **FT8 mode-exit crash FIXED** (real, serial-captured "Load address misaligned" → `ft8_decode_worker_task`): decode task tore down the core-0 worker's queue/semaphore and returned (freeing its stack) after a fixed 50 ms delay while the worker could still hold a `job` pointer into that stack; now JOINS via new `s_worker_exited` (worker gives it before `vTaskDelete`, teardown waits bounded 12 s) — `ft8_test.c`. **WiFi on/off applies LIVE** (`panadapter_wifi_set_enabled`, `wifi.c` — enable connects, disable disconnects + `s_wifi_user_disabled` suppresses the retry loop; was boot-only) + **WiFi modal pre-fills stored password** so Save doesn't wipe it (the "forgets password/reason=210" bug) + Save honours the on/off toggle (`panadapter_wifi_update_credentials`) + WiFi-setup closes the drawer. **FT8/FT4 freq persisted** (new NVS `ft8_freq_hz` default 14074000; `settings.c/.h`, `apply_freq_preset`, `ui.c` FT8-entry seeds snapshot) so FT8 stops inheriting the panadapter VFO. **Band picker** 2-col when >6 bands + bogus "11" band filtered at the `cat.c` scan. **Band-plan** frame around the visible-span window (`s_bp_knob`, near-transparent) + 6 m segments (`bandplan.c`) + centre snaps to whole kHz + tap uses clean touch-down x. **Point-to-tune** commits `s_target_freq_hz` (cursor value, no lift jitter); waterfall cyan cursor now a trail-free overlay (`s_wf_cursor`) driven from `ui_push_spectrum` (glued to spectrum line). **Drawer sliders** `ADV_HITTEST` (knob-only) + `pad_hor=15` (full knob) + scroll-to-top on open. **Memory recall** DiGi-gated in FT8/FT4 (`memory_modal.c`). **Antenna Tune** own `tune_modal.c` window. **FT4 stuck-watchdog false alarm FIXED** (`ft8_test.c`, Samuel W7STF): the zero-decode audio-reset watchdog hardcoded its toast/log as "FT8" and used a fixed 8-slot threshold = only ~60 s in FT4 (vs ~120 s in FT8), so a merely quiet FT4 band (empty decode list is routine there) tripped a spurious "FT8 stuck — resetting audio" reset; now protocol-labelled and **wall-clock** based (macro renamed `FT8_STUCK_RESET_SLOTS` → `FT8_STUCK_RESET_MS` 120000, divided by `ft8_op_mode_slot_ms()` → 8 FT8 / 16 FT4, same ~120 s dwell in both modes). **AM has no selectable BW** (QMX one fixed 150–3200 Hz filter, `FW;` get-only — `docs/qmx-1_04-cat-comparison.md` §4.5). Full writeup `docs/version-history.md` v0.19.5.

### v0.19.4

v0.19.4 — FT4 usability: four stacked faults, each masking the next (bench: FT4 went from no-decodes/no-QSOs to a completed logged QSO). (1) **shared FFT scratch** — the 2-monitor capture pool gave each monitor its own kiss-FFT buffer; with internal SRAM starved the 2nd spilled to PSRAM → its STFT ~10x slower → every slot on that buffer decoded 0 (FT8's 15 s slot hid it, FT4's 7.5 s didn't). All monitors now share ONE FFT config pinned to internal SRAM (`ft8_test.c` `build_monitor_pool`/`free_shared_fft`). **Safe only because `monitor_process` is capture-task-only, one monitor at a time, strictly sequential (decode works on the pre-built waterfall, never the FFT) — do NOT split back to per-monitor buffers or the PSRAM-spill returns.** Also halved internal-FFT RAM, heap min 6→13 KB. (2) **stuck-decoder watchdog** gated off during TX/QSO + threshold 2→8 (`FT8_STUCK_RESET_SLOTS`) — `cand` is ~always 140, so the real trigger was just "2 zero-decode slots"; its IQ+floor reset wiped the decode list mid-QSO, timing out contacts. (3) **auto-sync per-slot clamp** `FT8_AUTOSYNC_MAX_STEP_MS=20` — FT4's noisy ±800 ms raw offsets × 0.3 gain = ~250 ms clock jumps/slot, visibly shifting the slot boundary; clamp preserves consensus-tracking but caps the visible step. (4) **slot-parity display** (`ft8_screen_view.c` bar/label + per-row E/O) was hardcoded to `/15` (FT8 grid) → E E O O in FT4; now uses `ft8_op_mode_slot_ms()` (per-row rounds whole-sec `last_utc` to nearest slot index). Plus `ui_toast()` now takes `display_lock()` (was corrupting LVGL from the decode task → wedged the pipeline); QMX `Q9;` IQ readback waits 150 ms for the write-echo before checking; freq keypad translucent (top-bar only); settings-drawer declutter (removed Snap-to-signal + FT8-sync-lines, both features force-off via `const` flags; moved Band-plan region under Callsign & Grid; FT8-only sections built last so they don't gap Panadapter mode). Full writeup in `docs/version-history.md`'s v0.19.4 entry. v0.19.3 — QMX IQ-mode handshake retry (up to 4 attempts at link-up, was single-shot) + persistent on-screen warning banner if it never confirms (`cat.c`/`ui.c`, see "`Q9 1;` (IQ mode enable)" section above) — fixes a real field-confusing bug (Dirk DK7CVD, groups.io #172933) where a failed handshake silently left IQ mode off for a whole session, making the spectrum appear shifted/mirrored and tunable across the full 48 kHz window. Full writeup in `docs/version-history.md`'s v0.19.3 entry. NOTE: this branch-state cell's per-version detail stopped being maintained after v0.18.8 (v0.19.0–v0.19.2 shipped but were never backfilled here) — `docs/version-history.md` is the authoritative changelog; treat this cell as a pointer to recent work, not a complete record. v0.18.8 — ARRL Field Day FT8 exchange mode (new `ftx_message_encode_arrl_fd`/`decode_arrl_fd` in `components/ft8_lib/ft8/message.c` — bit layout + 86-entry section table verified byte-for-byte against WSJT-X's `packjt77.f90`; `ft8_qso.c` integration; Filter-modal class/section UI with a live always-accurate TX preview and full lock-except-Cancel while the mode is on; `CQ FD` auto-tag on Call CQ, replacing any other modifier; ADIF `CONTEST_ID`/`STX_STRING`/`SRX_STRING`/`ARRL_SECT`/`MY_ARRL_SECT`) plus FT8 simulation mode (new `ft8_sim.c`: two phantom stations CQ and reply via the real encode→GFSK-synth→decode pipeline, `ft8_qso_get_state()`-driven reply content, hard TX interlock in `ft8_tx.c` so a connected QMX is never keyed, breathing red full-screen border while active). Three new self-tests (bit-level ARRL FD round-trip, full GFSK-synthesis-through-real-decoder e2e, plain-CQ synth/decode) all PASS on hardware. Full writeup in `docs/version-history.md`'s v0.18.8 entry. Flasher re-verified safe (unchanged from v0.18.7's 0x0 fix); merged bin/flasher zip deliberately not built/published this release pending manual flash confirmation. v0.18.7 — FT8 decode-yield gap CLOSED (controlled A/B confirms v0.18.6's fix set was sufficient — see below), auto-answer robot un-shelved (live TX, permanent on-screen disclaimer), CQ tone auto-relocation on clash, SNTP/QMX time-priority bug fix + new continuous damped FT8-derived auto-sync, own-call highlight cache now refreshed live (not just on FT8 entry), FT8 Filter modal checkbox-sizing fix (textless-checkbox-plus-separate-label construction, all 8 now uniform) + Priority dropdown restyle, recovery-flasher port auto-detection (was hardcoded COM3 / wrong macOS device glob, hit a real field report from Samuel W7STF). Full writeup in `docs/version-history.md`'s v0.18.7 entry. v0.18.6 — FT8 decode-yield investigation, RST_SENT fix, distance-in-miles, diag-log dot. **FT8 decode-yield**: three real regressions found and fixed between v0.18.0 and v0.18.5, none of which the v0.18.5 band-aid actually closed (it disabled the two things CW audio *does*, but missed the task it spawns). (1) `cw_audio_init()` in `main.c` was never disabled alongside `cw_audio_preopen()` — it unconditionally spawned `cw_audio_task` at **priority 6 on core 1**, above `fft_task` (4, the audio ring's sole consumer for both panadapter and FT8 capture) and both FT8 tasks (1), looping forever on a 120 ms `vTaskDelay` even though `s_codec_ready` could never become true; ~125 preemptions of `fft_task` per 15 s slot, all session, on every release since v0.18.1 — now also commented out. (2) The v0.18.1 emergency revert (4a588fc) threw out 3/4 of a separately-validated fix (`d140485`) along with the actual e07f114 regression it was caught up with; only the FT8 double-spawn guard was ever cherry-picked back (6f878f6). Restored: `cat.c` poll_task tolerates ~20 consecutive transient CDC failures before giving up instead of dying permanently on the first one (was freezing `cat_get_frequency()`/`cat_get_mode_str()` for the rest of the session); FT8-entry DiGi-forcing and mode-restore go through `cat_request_mode()` (poll-task routed, retried) instead of a rate-limit-droppable direct `cat_set_mode()`; `ui_save_snapshot()` captures the freshest UI-commanded freq (`s_last_qmx_freq_hz`) not the lagging poll value; `memory_modal.c` recall uses the same optimistic-display + poll-task-mode pattern instead of a stale timer-based direct write. (3) `ui_push_spectrum()` (10 Hz, core 0, same priority as `audio_task`) did an unconditional `lv_obj_set_style_opa()` call every tick regardless of mode or whether the passband fade was active — LVGL style-sets can trigger an invalidate/redraw even when unchanged, a continuous cost on the core that competes with USB audio drainage; now skips the call unless the value changed. Root-caused via empirical diff against the `v0.18.0` git tag after the user found no v0.18.1+ release matched v0.18.0's sustained yield even with the v0.18.5 band-aid applied. Measured same-night same-band A/B (fading conditions, so absolute numbers are conservative): v0.18.0 ~23 decodes/slot (5-slot sample); HEAD with fix (1) only ~12/slot (8-slot sample); HEAD with all three fixes ~15.2/slot (31-slot sample) — a real ~25% improvement from fix (3), but the gap to v0.18.0 looked **NOT fully closed** at the time. **UPDATE (2026-06-26): CLOSED.** A controlled same-time-of-day A/B (midday, stable high-pressure conditions, 20 m, full chip erase before each flash, v0.18.0 rebuilt in a separate worktree) gave v0.18.0 and HEAD an *identical* 15.38 decodes/slot mean across 60 slots each, with HEAD's distribution if anything tighter (stddev 5.70 vs 6.65) and no decode-collapse cliff in either run. The earlier "gap" was the band-fading confound this section already suspected — different few-minute windows as the band faded through the evening, not a code regression. See memory `project_ft8_sparse_decode_investigation` for full history and the methodology (including an unrelated build-tooling snag: v0.18.0's `main/idf_component.yml` pins `esp_lvgl_port` as `^2.5.0`, which today resolves to 2.8.0~1 — incompatible with the locked LVGL 9.2.2; had to relax it to `~2.5.0` in the throwaway test worktree only to get a clean build of the old tag). **Also shipped**: FT8 CQ-run RST_SENT bug fix (`ft8_qso.c` `cqrun_answer()` — responder sending RR73/73 immediately never set `s_rst_sent`, ADIF logged "599" instead of their actual SNR); FT8 distance-in-miles display toggle (`distance_in_miles` setting, drawer checkbox, `ft8_screen_view.c` conversion); bottom-bar red breathing diag-log dot (anchored to the battery-text's actual right edge via `lv_obj_align_to`, not a fixed offset) + the firmware-version label un-hidden (was hidden in 8d968f3 to avoid clock overlap; the dot+version now coexist). v0.18.5 — band-aid for the FT8 decode regression (see v0.18.6 above: incomplete, did not fully restore yield) + a critical bootloader-corruption hotfix saga. **Band-aid**: `cw_audio_preopen()` (main.c) and `dsp_cw_forward()` (audio.c) disabled — the two hot-path calls e07f114 (v0.18.1) added that degrade FT8 yield 2–3× even when CW audio is off. **FT8 double-spawn crash guard restored** (`6f878f6`): the v0.18.1 revert (`4a588fc`) had also thrown out the `s_ft8_task_alive` single-instance guard, re-enabling the fast-toggle crash it was added to fix — restored standalone (the rest of that commit, `d140485`, stayed missing until v0.18.6 above). **Bootloader corruption hotfix**: the `v0.18.5-hotfix` flasher build wrote the merged firmware to flash address `0x0` instead of `0x10000` (the app partition), overwriting the bootloader on every unit it was used on — caused an 18-hour field outage. Fixed in both `flash.bat`/`flash.command`; a `v0.18.5-hotfix-RECOVERY` release + `tools/QMX-Panadapter flasher/recovery-files/` (full-chip-erase recovery scripts) shipped to recover already-bricked units. v0.18.4 — band-nav + FT8 decode fix + one-finger tuning; `feat/panadapter-bandnav-ft8-robot` merged in (6b31000) with the **robot SHELVED**. **Band-plan strip** (`util/bandplan.c/.h`): CW/Digi/Phone colour strip below the freq axis tracking the VFO; "Band-plan region" drawer selector (Auto/R1/R2/R3). **One-finger pan/stroll** (`ui.c` `pinch_poll_cb`, `npts==1`, `PAN_THRESHOLD_PX=70`): one-finger horizontal drag slides scope+waterfall with a centre-freq readout, retunes on release clamped to band edges; replaced the old two-finger stroll (two fingers = pinch-zoom). **Snap-to-signal** drawer toggle (`s_snap_to_peak`, NVS `snap_to_peak`, default on) gating `dsp_find_peak_hz_around`; **CW snap fix** (`4c8bd56`) — search centres on `ui_get_if_offset_hz()` (12 kHz + CW LO offset + trim) not bare 12 kHz, so it no longer misses the carrier in CW (on-air re-verify still pending). **Band-aware worked-before** (callsign+band, `adif_log.c/.h`). **ROBOT SHELVED** (`ft8_robot.c/.h` complete but live-TX, not soaked): `ft8_robot_tick()` hard-returns at the top — never keys the radio regardless of `robot_en` in NVS/config; `ft8_filter_modal.c` robot checkbox + Priority dropdown greyed (50% opa) + inert (tap → `ui_toast("Work in progress....")` via `robot_wip_cb`), `robot_en` forced false on save + always shown unchecked. `ui_toast()` de-static'd + declared in `ui.h`. To re-enable later: drop the `ft8_robot_tick` guard + un-grey the modal. **Fix A — decoded tone recorded in real Hz** (`decode_candidate_range` in `ft8_test.c`): was storing `cands[i].freq_offset` (coarse FFT bin index relative to `mon->min_bin`, 6.25 Hz/bin) as `ft8_call_t.last_freq`, which every consumer treats as audio Hz → reply tone, CQ clear-tone scan, and TX-clash detection all off by ~`mon->min_bin*6.25` (~200 Hz) + ~6.25× scale error; now `freq_hz = (mon->min_bin + cands[i].freq_offset) / mon->symbol_period` (ft8_lib's own formula). Verified on-air: 45 decodes on busy 20 m, all in 213–2906 Hz, each station stable per cycle. **Fix B — partner's tone decoded first** (`decode_slot` reorder + `ft8_qso_get_priority_freq()` in `ft8_qso.c/.h`): mid-pounce (WAIT_RPT/WAIT_RR73 only) moves candidates within ±25 Hz of the partner's tone to the front of `cands[]` so the reply is found inside the `FT8_REPLY_TX_WINDOW_MS` (2500) immediate-slot window on a crowded band. Fix B's Hz compare depends on Fix A. v0.18.3 — display ergonomics. **Waterfall drawer controls**: new "Waterfall" settings section with live, NVS-persisted Black level (dB above per-bin floor→black, default 9), Contrast (dB span filling the colour ramp, default 45), Adaptive floor (0–100% blend between per-bin and a global mean floor, default 100), and FFT window selector (Blackman-Harris/Hann/Nuttall via `dsp_set_window()` rebuilding `s_window`). The waterfall colorisation constants in `render_waterfall.c` became live statics (`render_waterfall_set_black_level/_contrast_db/_floor_blend`); defaults bumped +6→+9 / 30→45 dB for clearer strong signals; replaces the old compile-time flat-mode constants. **Display 180° flip** (`display_set_flipped()`/`display_is_flipped()` in display.c → `LV_DISPLAY_ROTATION_270`): "Flip 180°" toggle at the TOP of the drawer (centered checkbox so it isn't hit by accident), for upside-down mounting/cable routing; touch follows automatically, only the raw-coord pinch handler in ui.c needed a pan-direction flip; NVS `disp_flip`, applied at boot. **Settings title** bumped to montserrat_48 (body stays 28). **Image rejection — INVESTIGATED, NOT SHIPPED (reverted):** a frequency-domain per-bin image canceller AND a manual by-eye I/Q null were both built and reverted. The ghost the user reported is a **48 kHz sample-rate alias** (= QMX USB-audio rate), a QMX-side anti-aliasing trait NOT removable in our DSP — NOT a within-window I/Q mirror image. Blind per-bin cancellation also actively *amplifies* images when both sidebands carry signal (the normal case here). `iq_balance.c` is back to adaptive-only; do not re-attempt blind FFT image rejection (see memory `project_image_reject_dead_end`). v0.18.2 — stability patch (WiFi/web). **Idle reboot RESOLVED** (the v0.18.1 KNOWN-OPEN): units left running with WiFi up + a browser on the web UI reset after a few min — serial backtrace showed `esp_dma_capable_malloc: Not enough heap memory` → `assert sdio_rx_get_buffer` in ESP-Hosted's `sdio_read_task`. Root cause: SDIO RX ran in **streaming mode** (`H_SDIO_HOST_RX_MODE`), whose `sdio_rx_get_buffer()` re-allocs a fresh contiguous **internal DMA** buffer per larger burst (`MEM_ALLOC`→`esp_dma_capable_malloc`, extra_heap_caps=0, never PSRAM); with ~192 KB internal free, sustained WiFi RX eventually can't get one. Fix = switch SDIO RX to **`RX_NONE`** (`CONFIG_ESP_HOSTED_SDIO_OPTIMIZATION_RX_NONE=y` + the `CONFIG_ESP_SDIO_*` alias copy in `sdkconfig`), which uses the recycled fixed-size mempool (`mempool_alloc` SLIST free-list, `CONFIG_ESP_HOSTED_USE_MEMPOOL=y`) — after warm-up zero runtime DMA allocs. Soaked 13+ min w/ browser vs crashes <4.5 min. NOTE: toggling `SPIRAM_TRY_ALLOCATE_WIFI_LWIP` is INEFFECTIVE here (WiFi runs on the C6; host LWIP offload didn't change the 192 KB internal free) AND its Kconfig side-effect silently flipped `ESP_WIFI_TX_BUFFER_TYPE` dynamic→static — reverted, keep it off. **Web UI freeze/reconnect fixed:** `webserver_ws.c` abandoned stale WS sockets without closing them → a few freeze/reconnect cycles exhausted `LWIP_MAX_SOCKETS` (`accept: errno 23 ENFILE`) and the server stopped accepting; and one transient `EAGAIN` send tore the whole session down. Now `httpd_sess_trigger_close()` on takeover + on giving up, tolerate `MAX_FAIL_STREAK=15` (~1.5 s) transient send failures before closing. Plus `sdkconfig`: `LWIP_TCP_MSL` 60000→10000 (TIME_WAIT was holding slots ~120 s — the real connect-storm cause), `LWIP_MAX_SOCKETS` 10→16, `LWIP_TCP_SND_BUF/WND` 5760→11520 (smoother stream), `webserver.c` `config.max_open_sockets=10`. Result: steady 10 fps, no teardown. **BW from web fixed:** web `set_bw` for CW (hz<1000) called `cat_set_passband_hz()` = Kenwood `FW<nnnn>;` which the QMX rejects (`?;`) → did nothing; now new `cat_request_cw_passband()` (`cat.c/.h`) defers `MMCW|CW passband=` through the poll task (same pattern as `s_pending_ssb_bw`), web CW branch + touch `bw_preset_cb` both use it; `cat_request_ssb_bandwidth()` now also calls `ui_update_passband_width()` so the label syncs for the web path (FW; is pinned-off in SSB so no poll response refreshes it). v0.18.1 — config backup/restore + clean-flash + a fast-toggle crash-fix batch. **Config I/O** (`main/storage/config_io.c`): web `GET/POST /api/config` export/import ALL settings + memory channels as an editable INI text file (`qmx-config.txt`; sections `[settings]`/`[cq]`/`[ft8_filters]`/`[memories]`). Import MERGES (only present keys/sections applied, unknown ignored) via the existing `settings_set_*` + `mem_channels_set`, then `settings_flush()`; memory channels live, other settings on restart; includes secrets (wifi_pass/qrz/eqsl) in clear text = full backup. Web UI **Config ↓ / Config ↑** left of Tab5Shot; `max_uri_handlers` 14→16; POST uses a full-body recv loop. **Flasher** (`tools/QMX-Panadapter flasher/` flash.bat + flash.command): optional CLEAN flash — prompts normal vs clean; clean adds esptool `write_flash -e`/`--erase-all` to wipe the whole chip (NVS+SPIFFS), clearing stuck state e.g. WiFi-off (Ian); explicit warning lists what's erased (wifi pw, callsign/grid, memories, ADIF log). **Fixes (Ian G4LXX + a serial-caught crash):** memory recall froze the Tab5 display + then blocked band change — recall did a direct LVGL-thread `cat_set_mode` that raced the FA/MD/FW poll and garbled FA responses; now optimistic `ui_update_frequency` + deferred `cat_request_mode` + forced (non-rate-limited) freq write (`memory_modal.c`). Panadapter↔FT8 sticky freq was lost + FT8 inherited the panadapter mode: the CAT poll task exited on a SINGLE transient TX timeout (froze `cat_get_frequency()`) — now tolerates ~20 in a row (`cat.c`); the sticky snapshot captures the freshest UI freq (`s_last_qmx_freq_hz`, not the lagging poll value); FT8 is force-set to DiGi on every entry via `cat_request_mode` and the restore's mode step now uses the poll task instead of a rate-limit-droppable `cat_set_mode` (`ui.c`). Fast Panadapter↔FT8 toggle could spawn a SECOND `ft8_task` that clobbered the shared `s_decode_queue` → `xQueueReceive(NULL)` assert/reboot — single-instance `s_ft8_task_alive` guard in `ft8_self_test` + NULL-queue check in the decode loop (`ft8_test.c`; see memory `project_ft8_double_spawn_crash`). NOTE (**superseded 2026-08-20 by #117** — a crash record now survives the reboot and reaches `/api/log`; see the crash-record section under Diagnostic logging. True as written at the time): panics print straight to UART and bypass the web `/api/log` ring — only a continuous serial capture catches the backtrace (`scratchpad/cap_serial.ps1`). (The idle/long-uptime reboot that was KNOWN-OPEN on v0.18.1 was root-caused and fixed in v0.18.2 — see the v0.18.2 summary above.) v0.18.0 — FT8 decode rework for timeliness + a batch of field-reported fixes. **Decode:** (1) streaming STFT — the waterfall is built block-by-block during capture (`dsp_ft8_capture_begin/progress/finish` in `dsp.c`), not after the slot; (2) dual-core decode — a core-0 helper (`ft8_dec0`) decodes odd candidates while the decode task takes even (monitor **pool of 2**; each monitor's STFT window relocated to PSRAM to spare internal heap, ~37 KB free vs ~9 KB); (3) **reply-on-immediate-slot** — `ft8_task` polls `ft8_tx_should_run_this_slot` mid-capture during the opening `FT8_REPLY_TX_WINDOW_MS` (2500) and fires a freshly-armed reply on THIS slot instead of a cycle later (can't misfire — only fires a legit correct-parity arm; validated on-air at +1032 ms; fixes the busy-20 m one-cycle lag Dave G4FRE reported). `FT8_FIND_MIN_SCORE` 10→5 (deeper search). **dBm scale** restored on the spectrum (normal = dBm, flat = dB-above-floor) via right-edge centered labels (`update_db_scale`, `s_grid_dbm`/`s_grid_flat`, corner labels hidden) + web spectrum labels. **Fixes:** memory-channel freq (`ui_freq_picker_open` now pre-fills dotted MHz.kHz.Hz — a dotless string made `freq_buf_to_hz` cap at 3 digits, so 14020000 read back as 140; Ian G4LXX); tap-to-tune reversal (`dsp_find_peak_hz_around` aliased once a tap's baseband crossed +24 kHz Nyquist in the display's right quarter → large negative offset → tuned DOWN; now offsets from the tapped center, always within ±radius; Ian G4LXX); band lockout (`band_preset_cb` falls back to band center via `legal_band_edges()` ONLY when the per-band NVS recall freq is out of band — recall otherwise preserved, see [[feedback_per_band_freq_recall]]; Ian G4LXX); web WS stuck on "reconnecting" (`ws_uri_handler` is now last-connection-wins instead of refusing a reconnect while a half-open socket lingers); Roy's WiFi double-STA-start guard; macOS flasher docs (brew/Gatekeeper/`bash flash.command`; John K7JFW). NOTE: magnitude-domain iterative subtraction was prototyped and REVERTED — ineffective (see memory `project_ft8_decode_v0_18_0`); the real more-decodes path is coherent time-domain subtraction (long-term). v0.17.0 — Tab5 snap-on keyboard support (SKU A164, STM32 I2C slave 0x6D, String mode — see "Tab5 snap-on keyboard" section above), WiFi SSID scan-and-pick in the WiFi setup modal (`Scan` button lists nearby networks, tap fills the SSID field exactly — no case mismatch), boot-crash fix (held the LVGL lock across all of `ui_init` to close an intermittent display-layout race during UI construction, hit mostly on newer ST7121 units), and password show/hide reverted from a checkbox back to an eye-icon button under the Scan button. v0.16.2 — QRZ Logbook + eQSL ADIF upload from the web UI (see "QRZ Logbook upload" / "eQSL upload" sections above), plus the mbedtls PSRAM fix that unblocked outbound HTTPS entirely. FT8 sync precision: robust outlier-rejecting average across all decoded candidates in a slot (was a single-candidate value that could be a false sync hit — the "SS run-away" reports), plus a sub-second rounding fix in the time-sync modal's SS display and a brief blue-border flash (`SS_FLASH_MS=30`) on every fresh measurement. FT8 decode list: own-call rows now render inverted (red fill + white text) instead of red-on-black (Ken KF0AYY readability report). QSO override buttons (Re-send/RR73/73) widened to fill the full left-pane width (Re-send 20% wider than RR73/73, since it carries more text). Freq keypad 10-Key/Phone layout now persists across reboots (`freq_kp_calc` NVS key). Web UI: bottom-bar IP address removed, action buttons reordered (ADIF/QRZ/eQSL/Diag/Tab5Shot) and restyled to match the top-bar pills' amber-hover look, new Tab5Shot screenshot link, S-meter scale labels enlarged/brightened, WiFi indicator swapped from emoji to SVG. v0.16.1 — WiFi crash fix on first credential save: `ensure_sta_netif()` defers the WIFI_STA_DEF guard to just before each `esp_wifi_start()` call (old guard ran before SDIO/C6 link was up, causing duplicate default STA handler → `netif_add` assert on new Tab5 units with newer C6 firmware, Roy's case). Context-aware Re-send button label: shows "Re-send / JO45" / "Re-send / -07" / "Re-send / R-07" depending on exchange state (`ft8_qso_get_cur_extra()` + `s_lbl_resend`). FT8 row selection UX: hold threshold 700→250 ms, 80 ms dim preview highlight, 20 px jitter tolerance (Ken KF0AYY POTA field report). FT8 time calibration modal (`main/ui/ft8_time_modal.c`): [HH]:[MM]:[SS] panel accessible from FT8 screen via **Filter → Sync Time**; SS auto-syncs from decoded FT8 signal timing (sub-second correction via `time_sync_apply_correction_ms()`); HH/MM editable via numpad for manual override; blue SS frame = live tracking, tap to lock; Apply calls `time_sync_set_manual()` when HH/MM are edited, `time_sync_apply_correction_ms()` for SS-only; bottom bar shows "UTC(FT8)" after FT8-derived correction; `TIME_SOURCE_FT8` added as 5th time source. v0.16.0 — ADIF QSO logging (`main/adif/adif_log.c`, `/spiffs/qso.adi`, web `/api/adif` download + `/api/adif/clear`); worked-call cache at boot for "Exclude worked-before" filter; SNTP-authoritative time sync (QMX only applied when SNTP stale >10 min); FT8 pounce calls `ft8_find_clear_tone_hz()` instead of the CQ station's own tone; CQ-run holds our CQ tone throughout the exchange (not overwritten with caller's tone); `PC;` power calibration ÷5 (was ÷10); drawer labels montserrat_28. v0.15.18 — TX clash warning: `ft8_tx_is_clashing()` in `ft8_tx.c` scans the heard-station table against our armed TX tone (±1 bin / 50 Hz guard); ARMED/ACTIVE status label turns red-orange (0xFF4010) with "⚠ FREQ BUSY" when a collision is detected, normal amber (0xFFA040) otherwise. Deferred CAT mode write: `cat_request_mode()` in `cat.c` queues a mode change via `s_pending_mode_digit` (same poll-task drain pattern as `s_pending_ssb_bw`), avoids CDC race when mode and frequency writes come from the LVGL thread. WiFi on/off toggle: "WiFi initiated" checkbox in the settings drawer WiFi section, NVS-persisted (`wifi_en`), WiFi is only brought up when this is checked — useful for field/POTA use where WiFi is not needed. Show-password redesign: WiFi modal show/hide converted from an eye-icon button to a "Show password" checkbox below the password field; password textarea widened to 820px (was 700px + button). Drawer checkbox styling: IQ balance, flat-spectrum, diagnostic-log drawer controls converted from LVGL switches to themed square checkboxes via `make_drawer_checkbox()` helper in `ui.c`; consistent visual language across the drawer. FT8 left-pane spacing: `pad_all(16)` replaced with `pad_top(8)/pad_bottom(16)/pad_left(16)/pad_right(16)`; freq label y-pos 80→67, slot count y-pos 148→120, slot bar y-pos 159→131 — tighter layout. v0.15.17 — Global Tab5 RTC time sync: RX8130CE supercap driver (`rtc/rtc.c`), `time_sync` orchestrator, periodic QMX TM; poll, SNTP→RTC write-through; QSO override buttons (Re-send/RR73/73) during active FT8 exchange; "Show only CQ callers" display filter; SWR auto-reset after trip (TX;/RX; latch clear) — see CLAUDE.md RTC section. v0.15.15 — FT8 CQ-run reply filter modal + TX power/SWR readout: new "Filter" button on the FT8 screen opens `ui/ft8_filter_modal.c`, an include/exclude editor for the CQ-run auto-reply picker and the live decode list. Two "include" and two "exclude" fields (each independently toggled via plain checkboxes, not exclusive radios) are matched against the *whole* decoded message text (`ft8_call_t.last_text`) — not just the callsign — via `ft8_filter_match()`/`ft8_filter_contains_any()` in both `ft8_qso.c` (`scan_for_reply_to_me`) and `ui/ft8_screen_view.c` (`rebuild_list`). Each field accepts multiple space-/comma-separated terms (e.g. "POTA SOTA" or "JA, VK"), matching on ANY. Standalone "Exclude plain CQ callers" ORs into the existing `hide_cq` logic; "Exclude worked-before" is UI-only pending the ADIF log (v0.16.0). Persisted as a single `ft8_filters_t` NVS blob (`settings_set_ft8_filters()`). Modal layout iterated for big-finger touch: montserrat_24 throughout, 8px-padded checkbox indicators 16px clear of their textareas, Save/Cancel spread vertically down the right edge, placeholder text in the muted colour. Also added `cat_query_power_swr()` (`PC;`/`SW;` CAT query, valid only while keyed) and `ft8_tx_get_last_power_swr()`; the FT8 status line briefly shows "Last TX: X.XW SWRx.xx [Ns]" after each burst. v0.15.14 — Keyboard shift-label fix: the iPad-style abc/Abc/ABC shift cycle (`ui/ui_theme.h`) relabels the shift key to "Abc" in the pending single-shift state, but LVGL's built-in `lv_keyboard_def_event_cb` types any label it doesn't recognise as a control key ("abc"/"ABC"/"1#"/symbols are recognised, "Abc" is not) and runs *before* our cycle handler — so tapping Abc→ABC inserted literal "Abc" into the field. `ui_theme_keyboard_attach_caps_cycle()` now removes the built-in handler and makes `ui_theme_kb_shift_cb` the sole VALUE_CHANGED handler, calling the built-in explicitly for non-shift keys but never for the shift key. Not a delete-after-type fix: fields set `max_length`, so a full field silently drops LVGL's insert and a blind 3-char delete would eat real input. Reported by Michael KZ4LY. v0.15.13 — FT8 decode throughput fix: `ft8_estimate_snr_db()` recomputed the slot noise floor (a `powf` over the entire decoder waterfall) **per decoded message**, so a busy slot spent 9–18 s — longer than the 15 s slot — re-deriving the same value, overran the slot, and corrupted the *next* slot's concurrent audio capture; the decode list then filled with one slot-parity at a time and flipped/emptied. Split into `ft8_estimate_noise_db(mon)` (once per slot, lazy on first decode) + `ft8_estimate_snr_db(mon, cand, noise_db)` (cheap signal loop). Decode 9–18 s → ~1–2 s; both parities decode; throughput ~2×. Hardened the capture pipeline as defense-in-depth: 4-buffer pool + `s_buf_busy` in-use guard (capture never reuses an in-flight buffer; logs + drops instead of corrupting), `FT8_DECODE_BUDGET_MS=11000` safety net (now never hit), LDPC iters 60→30 (all in `ft8_test.c`). NOT core contention (tried decode→core 0, made it worse) and NOT buffer-reuse corruption — root cause was the per-message noise recompute. Also dynamic per-bin waterfall noise floor with adaptive black level. v0.15.12 — Sticky Panadapter/FT8 settings (switching modes saves/restores band/mode/bandwidth/frequency/zoom for each mode independently via `ui_save_snapshot()`/`ui_restore_snapshot()`, staged CAT writes on a short timer); FT8 "Preset: xx.xxx MHz" swipe-down opens the freq dropdown (screen-level hit area `s_ft8_freq_hit`, shown/hidden with the FT8 view - do NOT also foreground `s_container` on show(), as that's a near-full-screen opaque pane that covers the left/right edge-swipe grip handles when shown at boot in FT8 mode); UI colour theme consolidation (`ui/ui_theme.h` - shared `UI_COLOR_PRIMARY` tokens, single-cursor textarea focus, iPad-style abc/Abc/ABC keyboard shift cycle at montserrat_28) applied to CQ presets/identity/memory/FT8 TX/WiFi modals; WiFi password show/hide toggle; taller memory-grid cells; faint vertical "Stef OZ1LAV" operator-signature watermark drawn last (on top of waterfall/bottom-bar) and non-clickable. v0.15.11 — Diagnostic logging: opt-in **Diagnostic log** switch on the top row of the settings drawer (kept visible in FT8 mode) captures all ESP_LOG output to a 512 KB PSRAM ring (`util/diag_log.c`, vprintf hook installed first in `app_main`), downloadable via web `GET /api/log` ("Diag log ↓" in web UI bottom bar) or USB serial; persisted (`diag_log` NVS key). Rich enable header (Tab5+QMX fw, MAC, chip rev, reset reason, uptime, heap, callsign/grid, WiFi+QMX state). CAT RX logged per-line but **de-duplicated** (`diag_log_rx()` drops repeat FA/MD/FW poll responses; poll TX replaced by a 10s heartbeat) so steady-state is ~0 lines/s. QMX firmware read via `VN;` at link-up (`cat_get_qmx_fw()`, dev bench = `1_03_002`), shown in `/api/status` JSON, boot log, and diag header. `capture_serial_log.ps1` stamps a PC-side session header. README gained a top-of-file "Quick start" (cable/data-cable gotcha, one-finger edge-swipe nav + top-bar taps, required settings, what needs the QMX connected, diag log). Note: `reset_reason=panic/exception` also covers a button force-reset (no clean-shutdown path) — a real crash has a backtrace before it. v0.15.10 — Selectable SSB filter bandwidth in USB/LSB (2.5/2.7/2.9/3.2 kHz): writes BOTH QMX Menu-Manager items `MMSSB|Filter RX=` (committed, shows in radio menu) and `MMSSB|Bandwidth=` (live) to the same value, and drops `FW;` from the poll while a width is pinned (`s_ssb_bw_pinned`, USB/LSB only) since reading the filter makes the QMX revert it — SSB BW writes deferred to the poll task via `cat_request_ssb_bandwidth()`/`s_pending_ssb_bw` to avoid a CDC race; FT8 slot countdown bar glides smoothly (50ms `t_slotbar_cb`, ms range) and turns red during TX (`ft8_tx_get_status()==ACTIVE`); editable CQ presets (long-press Call CQ → `ft8_cq_modal`, 3 fields + radio select + "+ call grid" insert, NVS-persisted `cq_msg[3]`/`cq_sel`, Call CQ button label shows + short-tap transmits the active preset via `ft8_tx_build_request_text()` + general `ftx_message_encode`); freq keypad — top-bar opens empty, MHz/kHz keys replaced by a 10 Key/Phone digit-layout toggle (`s_freq_calc_layout`, digit read from button label at press) + Clear, mode row only shown for the Memory picker (`s_freq_picker_cb != NULL`); `settings_load_all()` now returns the live staged `s_pending` (instant reads, no NVS-flush lag); v0.15.9 — Edge-swipe gesture navigation replaces the burger button (right-edge swipe/grip opens settings drawer, left-edge swipe toggles Panadapter/FT8, bottom-edge swipe opens memory modal, all with "breathing" grip handles); snap-to-grid live tune cursor (cyan drag cursor jumps between absolute-frequency grid points instead of tracking raw touch, anchored independent of touch start); mode-aware snap steps changed (USB/LSB 500→250 Hz, FT8/digi/RTTY 100→500 Hz); fixed zoom>x1 overlay desync after retuning (`ui_update_frequency()` now calls `recompute_zoom_pan()`); top-bar/spectrum colour matching (passband-edge lines match BW label, VFO cursor matches Freq label, passband tint band at ~25% of that colour); v0.15.8 — Zoom-FFT passband centering at zoom>x1 (screen centers on the passband, not the dial, for off-center USB/LSB filters), amber VFO cursor and grey passband-edge lines repositioned to match and auto-recenter on CAT mode/filter-width changes (non-LVGL `recompute_zoom_pan()` to avoid an LVGL-cross-task freeze), per-zoom-level waterfall noise floor restricted to in-passband bins at every zoom level, zoom-FFT now engages on boot for persisted zoom>x1 (re-applied after `dsp_init()`), zoom-FFT EMA smoothing (alpha 0.6) across frames, removed bottom-bar memory-channel indicator, fixed memory recall not applying mode (CAT mode write was silently dropped by the 200ms TX rate-limiter, now sent via a delayed one-shot timer); v0.15.7 — S-meter no longer freezes once "RX: Capturing" starts (compute_and_publish_spectrum() now also runs every ~10 iterations inside the s_ft8_active branch on raw samples[]), FT8 freq preset label reworded to "Preset: xx.xxx MHz"; v0.15.6 S-meter redesigned as a visual tick-scale + bar (replaces "Signal: SX+Y" text), montserrat_22 labels, 0-68 scale (S1..S9+20); v0.15.5 memory-button frequency/mode picker, wider freq keypad with mode row, CAT mode-set-on-Enter rate-limiter fix, flat-spectrum floor reset on QMX power cycle (USB stays connected), S-meter fixed to track the IF-shifted VFO bin instead of the DC bin; v0.15.4 FFT-based FT8 SNR estimation; v0.15.3 top-bar Band/Mode/BW refresh fix + warmup round-trip, tap-to-enter frequency keypad, battery voltage + firmware version in bottom bar, RR73-as-grid fix, QMX RTC time sync for no-WiFi (POTA) FT8 timing, screenshot capture simplified

### Shipped in v1.26.3 — 2026-11-13

**A full QSO log no longer loses QSOs, and with an SD card in it no longer fills up: older QSOs move to the card. The SD file browser works with the QMX connected.**

**QSO log** *(Randy N4OPI, Gyula HA3HZ)*

- **A QSO is reported as logged only when it is saved.** When the Tab5's storage was full, QSOs were shown as logged and then lost (v1.26.2 and earlier). Now a QSO that cannot be saved is refused and the screen says so, and a full log can no longer be damaged.
- **"QSO log nearly full" is shown from 300 KB**, long before the limit, with what to do.
- **With an SD card in, older QSOs move to the card.** At start-up the Tab5 keeps about the newest 500 to 700 QSOs and moves older ones to `qso-archive.adi` on the card. `qso.adi` on the card is still your complete log, for your PC logger and for **Restore from SD**. A QSO that QRZ, eQSL, LoTW or Cloudlog has not sent yet stays on the Tab5. Without a card nothing changes, and the warning still applies.
- **A log that is already full** moves at the first or second start-up with the card in. To make room, the Tab5's own diagnostic log files are first copied to the card (`history/`) and then removed from its internal storage.
- **A lost log comes back from the card.** If the Tab5 starts and finds its QSO log missing (internal storage damaged by a power cut during a write), it restores the log from the card.

**SD card**

- **The SD file browser and downloads work with the QMX connected** *(Randy N4OPI)*. With the radio connected, the card was left too little memory and the browser failed.

**Known, not fixed**

- QSOs moved to the card cannot be edited or deleted on the Tab5. Edit `qso.adi` on the card with a PC.
- The log window counts only the QSOs on the Tab5.
- Moved QSOs are meant to keep a station marked as worked before. That is implemented, not yet proven on air.

### Shipped in v2.0.0 — 2026-11-15

**Every goal on the original roadmap is met. v2.0.0 adds MODE: RTTY, so the left drawer now holds the digital modes FT8, FT4, JS8, RTTY and WSPR, plus the CW page. Receive audio no longer breaks up on a busy band. No page is a beta any more.**

**MODE: RTTY** - a page of its own in the left drawer, under MODE: CW. See [RTTY](mkdocs/guide/rtty.md).

- **Receive on the device**, from the radio's I/Q, with no PC and no sound card. Tap a signal and the decoder locks on it; AFC holds the station through the gaps between overs; the speaker plays only the signal under the decoder's lines.
- **Auto speed, shift and polarity.** 45.45, 50, 75 and 100 baud; 170 to 850 Hz shift. A new reading is tried for 5 s and kept only if the copy gets clearly better.
- **Send.** Tap a callsign, then **CQ**, **Answer**, **Exch** or **73**, or type live from the on-screen, Bluetooth or snap-on keyboard. Sent text shows in red where it went. **STOP** ends an over at once; an over ends 3 s after the queue is empty, and after 180 s at most.
- **In the browser too**: the same page, including sending, and the station you are working is shared with the Tab5.
- The radio is switched to DiGi before an over, and both tones pass the **band guard** right before key-down. Each band keeps its own RTTY dial.

**Receive audio** *(T201)*

- **No more gaps or pitch drift on a busy band.** The audio rate was measured from what was read rather than what arrived, so lost audio slowed the rate further; on a busy band the pitch could walk off. Fixed, with a larger buffer from the radio.
- The web server now runs below the audio. On a heavily loaded Tab5 the web page can answer slightly slower; the audio does not break up.

**No betas**

- CW, JS8 and the 3.5 mm line-in input lose the beta label. Where a limit remains, its guide page states it.

**Also**

- **WSPR: the wsprnet count is the total since start-up**, not the last two-minute pass.
- **A large old QSO log can live on the card**: put it on the card as `qso-archive.adi`, and the Tab5 offers to use it as your log history *(Randy N4OPI)*. See [Settings](mkdocs/guide/settings.md#the-qso-log-and-the-card).
- Typed RTTY and CW text from the browser is sent in the order typed.
- The keypad reads a frequency typed without a dot in full (`14080000` was read as 140 Hz).
- Spectrum scale labels are centred on their ticks at every zoom; peak hold redraws less.
- CW Tune says "display busy" instead of "no spectrum yet" when the display is busy.

**Known, not fixed**

- RTTY Auto is proven on air against a clean and a damaged 75-baud station. It has not met a live contest pile-up or a real 50- or 100-baud station.
- The card-archive offer is proven in a host test on the real log code; it has not yet run on a Tab5.
- CW: the QMX has no command to stop text it already holds, so CW **STOP** drops only what the Tab5 still holds. RTTY STOP turns the tone off at once.

Commits: `v1.26.3..v2.0.0` - RTTY receive (R003-R029), RTTY transmit (R010), Auto (R028), receive audio T201 (`e20bd084`, `02afa55b`, `16dad59b`, `01cda9cc`, `d68a6420`, `bd2ba553`, `83157f40`), T199 `64737527`, T200 `f345efa2`.

### Shipped in v2.0.1 — 2026-11-15

**A fix for the card-archive offer from v2.0.0 (T199, Randy N4OPI).**

- **"Use them" and "Leave it" now work with WiFi on.** v2.0.0 applied the answer only in the card task's start-up pass. That pass stops once WiFi is up and the card is parked (about 12 s), and the question is asked at 45 s. So neither answer was applied, and the question came back 150 ms after each tap. An answered question no longer reads as open, and the parked task applies the answer: adopt (one header line in SPIFFS) or decline (NVS). Nothing on the device or card changed under v2.0.0.
- The worked-before index is built on the next start (2.5 s for 2,903 contacts / 550 KB), not over live WiFi.
- **The worked-before index names the archive it was built from (`qso-worked.idx` format QMXWIDX2).** QMXWIDX1 was accepted for any archive in that place: on bench1 a new archive kept 20 stale pairs and missed 7 real ones. The header now carries a fingerprint of the archive; a different file gives a rebuild. After a rotation MISMATCH the index is neither extended nor rebuilt. Old-format files are rebuilt once.

Tested on bench1 with a 2,903-record, 550 KB archive and WiFi on: offer, Use them, next-start index (2,891 pairs, checked on the PC), steady-state start, a foreign archive, and relink.

Commits: `v2.0.0..v2.0.1` - `0e1e3ade`, `a7876364`.

### Shipped in v2.0.2 — 2026-11-18

**RTTY logging, a movable log window, and the web radio's MP3 decoder replaced for licence reasons.**

- **RTTY QSO logging and contest mode (R030).** A QSO card over the waterfall (call, New / Worked on band / DUPE, parsed report and exchange, Log). 73 (TU in contest mode) or Log opens a confirmation dialog; nothing is logged unseen. `rtty_qso.c` parses the exchange: letter-shift misprints back to digits, the repeat when the first copy is damaged, a pair after our call wins. Tap-to-fill: with the dialog open, a tapped word goes to its field. Contest mode in its own NVS blob: `CQ TEST`, `CALL 599 NNN NNN`, `TU MYCALL`; the serial advances on Log. Dupes are this contest's RTTY QSOs on the band, from the device log and, once per boot, the card archive. Web: heard line, Log and Contest forms, `/api/cmd` `rtty_log`, `rtty_contest`, `rtty_word`. `13597952`, `e7acfa16`, `ce4a29f9`, `2b5b6131`.
- **Log a contact window (T204, Pete WK8S, GitHub #23).** No dimmed layer, so taps outside reach the page; dragged by its body (`ui/ui_drag.c`), clamped to the screen, keeps its place; moves above the on-screen keyboard. Compact layout, 340 -> 300 px. `c127b592`, `2b5b6131`.
- **Log button on the Panadapter page**, top right of the waterfall (140x52 at 1088,322, under the RIT readout). Opens the same window, which reads the mode from the radio. `61df2e2b`.
- **Edge grips.** A tap on the bottom grip opens Memory Channels; it answers a mouse click too, never opens over an open drawer, and no longer takes taps from the update line. The SelfSpotter map's right grip answers a tap. All closed-state grips 8 px from one constant. `54b4c7d3`, `c1469992`, `4338a30c`, `3db37b06`, `81dc3eda`, `eca834ac`.
- **RTTY page puts the radio in DiGi on entry** and at boot restore, as FT8 does; the previous mode returns to the panadapter on leaving. With the QMX in CW its audio sat ~1.5 kHz below the mark/space lines. `9e049996`.
- **TX interlock (T206), default OFF.** `tx_subnet_interlock` refuses a web request that would transmit unless its peer, from `getpeername()` on the request's socket and never from a header, is on the Tab5's subnet. 403 + `tx_interlock:true`. Stops are never interlocked. Drawer row under Server mode and Settings > Station in the browser. `check_tx_guard.py` refuses a build where a web TX site skips it. `1541d443`, `018dce35`.
- **Web radio MP3 decoder: Helix -> minimp3 (CC0), vendored at `components/minimp3`.** `chmorgan/esp-libhelix-mp3` is Apache-2.0 only as a wrapper; the Helix decoder in it is RealNetworks Public Source License 1.0, GPL-incompatible. Its standing patch is deleted (28 patches). Scratch hoisted to a static in PSRAM: decode-frame stack 17,312 -> 1,120 B on the target. Host A/B 15/15 bit-identical to upstream. On bench1, six stations: 2.6-4.8 ms decode per 26 ms frame, 0 underflows, 9.2 KB of 12 KB task stack free. `c030cfff`.
- **Linux/macOS flasher (T205, Mark N5OBC).** `flash.command` probes the stub with a time-limited `flash_id` and falls back to `--no-stub`; a requested clean flash drops to a normal one and says so, because `--no-stub` cannot erase. `flash-recovery.command` uses esptool 5 command names. `c44747f9`.
- Fixed: CW page showed stray characters at start-up (`cw_decode_line()` before `cw_decode_init()` left the grid copy uninitialised). `a8b37007`.
- Fixed: Semi QSK readback compared `OFF;` against `OFF`, so the mode was always unknown (since v1.24.2). `0797c9e1`.
- Fixed: web RTTY band-plan strip uses the Tab5's track (DiGi + margin + view). `964f57db`.
- Fixed: saved UI settings restored at boot under `display_lock`. `1c4037e4`.
- Fixed: web radio resume passed its own URL buffer as source and destination of a copy. `4d20ee1f`.

**Known, not fixed**

- T206's refusal has run only in `test/net_guard_harness.c`; bench1 has no second network.
- RTTY tap-to-fill on the Tab5 was not tried on a live signal.
- T205: host-harness tested; the stub hang on Mark's machine is unexplained.

**What can key the radio** - no new entry in the [unattended-TX inventory](https://github.com/SteffenLav/qmx-panadapter/blob/main/docs/unattended-tx-inventory.md). Its web row now says that, with **Refuse TX from off-network** on, a request that would transmit must come from the Tab5's own network. The RTTY Log and Contest controls do not transmit.

Commits: `v2.0.1..v2.0.2`.

### Shipped in v2.1.0 — 2026-11-22

**FT8 decodes about 20% more stations per cycle, the spectrum no longer breaks up on a busy band, and live spots work again.**

- **FT8: about 20% more decodes per cycle.** A second decode pass runs after the first on the strongest candidates the first pass failed to resolve, inside a 6 s budget. Measured on the air over 1213 cycles on 20 m: 11.26 decodes a cycle before, 13.62 after, +2,868 messages = +21.0%. The comparison is matched rather than a cross-version A/B: the first pass is unchanged from v2.0.2 (`FT8_MAX_CANDIDATES` 140, `FT8_FIND_MIN_SCORE` 5, `FT8_LDPC_MAX_ITERS` 30, `FT8_DECODE_BUDGET_MS` 11000, no standing patch changed), so the second pass's per-cycle gain is exactly what v2.0.2 would have missed on the same audio. Per build the gain ran 18.9%..28.1% with the band. The pass runs after the TX gate opens, so it never delays a reply; its decodes land about 2.5 s late, are shown and spotted, and never advance a QSO or arm TX.
- **The FT8 decode count was being overwritten.** The status line is one string written by two tasks each cycle - the decode count and the capture task's `RX: capturing...`. Whichever wrote last held it for the remaining ~15 s. Measured from a new status-change log: of 32 counts, the median survived 214 ms, the shortest 9 ms. `RX: capturing...` is now written only until the first cycle has decoded. `3f303fdd`, `d62e6939`, `10f1f949`.
- **The spectrum repainted in full on any live band.** The partial-invalidate test bounded the dirty rectangle in Y only, and the band is the union of every column's vertical change, so one tall signal invalidated all 1280x200. Measured on bench1: a dead band ran 22.8 fps with the partial path accepted on 100% of pushes; a live one ran 10.9 fps and was rejected on 94%. Now bounded in X as well, and the test is on area. `e9990eb3`.
- **RBN had collected nothing since 2026-11-06** - the source string did not match, and one query cannot serve both CW/RTTY and FT8. Split into two. `15d0fdc9`, `12d2925e`. FT8 spots from RBN dropped: 55 of every 80 sat in one 3 kHz slice. `145054f5`. The lane draws at most 30 visible. `cab82392`.
- **Overlays that are not canvas pixels now ride the pan drag** - RIT marker, spot lane, RTTY lines. `5a937306`.
- **WSPR publishes to wsprnet.org by default.** `KEY_WSPR_NET` is written only when the setting is changed, so a stored choice still wins. `b678d052`.
- **Auto Pounce is offered at the R-report step.** `10f0c448`.
- **A refused web transmit is now visible** - an opaque red toast any tap closes, used by every "did not transmit" refusal. `64a7d6d3`, `103b9c12`, `6567357a`.
- **New manual chapter, Remote Access** - Tailscale, WireGuard, the port-forward case stated plainly, what the TX interlock does and does not stop, and that stops are never refused. `65e5b53f`. The PDF builder works from an explicit chapter list and had no row for it, so it is wired in as chapter 11. `a91fe928`.
- Fixed: `status_task` held TWO `qmx_settings_t` at once - its own loop local and `status_battery_display_level()`'s. `sizeof` is 4268 B, measured from the ELF, so 8536 B of a 13312-byte stack went on a struct read for three booleans and a grid square. Found by Mark N8MH on a port of this code, who hit the stack-protection fault twice. `bac79528`.
- Fixed: a wake that ends server mode now unticks the drawer tick box. `988e35c8`.
- Fixed: the TX guard checkers walked only `.c`, so a keying site inside an included `.inc` was invisible and the count silently dropped. Found by Mark N8MH. `4ec17259`.

**Known, not fixed**

- `tools/audio_health.py` was not re-run on this build. It needs RX audio on - the `rx_audio` task parks when the speaker, web audio and RTTY are all off, and then prints nothing. Last real result: PASS on `988e35c8`, 58 windows, A1-A5 ok. The six commits since touch `status.c`, `settings.c`, `ft8_test.c`, `ft8_status.c` and `ft8_screen_view.c` - none the audio path.
- The decode measurement is from 20 m only.
- The FT8 subtract pass and OSD order 1 are built but compiled out; the second pass now spends the slot budget they would need.

**What can key the radio** - no new entry in the [unattended-TX inventory](https://github.com/SteffenLav/qmx-panadapter/blob/main/docs/unattended-tx-inventory.md). The second decode pass never arms a transmission.

Commits: `v2.0.2..v2.1.0`.

### Shipped in v2.1.1 — 2026-11-24

**A pounce that lost its station to someone else comes back, Tap to Auto-work, and a resizable spectrum.**

- **Busy-dropped pounce resumes and re-calls.** The busy-drop path never saved the resume record, so a station that answered us after the drop was ignored (HB9SFL, 2026-11-24). It now saves, and marks the record for re-call: when that station signs off (73/RR73/RRR) or calls CQ inside `QSO_RESUME_WINDOW_SEC`, while idle or running CQ, the exchange is restored once. Seen on air: IK2LHP and IQ5PJ re-called and logged. `469666cc`, `3d476e2a`. Up to four records. `70860ad7`, built for the Tab5 in `0bcd947a` (stringop-truncation the host compiler did not flag).
- **Tap to Auto-work** - Options box, off by default. `38a71a8a`, `ebb9063f`.
- **Auto-work pileup skips a caller not heard in their last two slots.** `295ad1ce`.
- **A cancelled pounce drops the orange highlight at once.** `4c001139`.
- **Late decodes from before a band change** no longer refill the list or get spotted (slot-time gate). `ad604b4e`.
- **T216: drag the spectrum/waterfall split** from the frequency scale, 100..400 px, persisted as `spectrum_h`. `ffc10eae`.
- **Per-strip spectrum invalidate** from Mark N8MH (`a6832e6b`), used only when every strip fits LVGL's 32-area invalidate buffer with 4 to spare. `06fdab26`. Not measured here: the wide case never occurred on bench1.
- **BLE wheel logging stalled the USB host.** Per-click wheel lines plus a hex line per report put 1.5-5.6 kB/s on the 115200 UART0 console; in a 30 s wheel test the USB host missed transfers in 8 seconds, speaker intake fell to 35 k smp/s and CAT timed out. Now a 10 s summary: 0 short seconds. `36d80cbc`. The general cost of a log line on UART0 is T218.
- **Web Listen in stereo for binaural CW** (frame type 0x04, ST mark). `fdd6a488`, `a1c6424c`. **Web spot pick re-frames** (`jump:true`). `585b3cae`.
- **TX interlock logs allows** (`c65a19b6`); NAT limit documented (`34496e70`). T217 closed: Randy N4OPI's router translates between his networks.
- DiGi plays as USB (`63a606a4`) was reverted before release (`5567fda7`): DiGi stays silent.
- Long dropdown list stays on screen and takes the wheel. `9b0db284`.

**Known, not fixed**

- Audio gate on `36d80cbc`, 48 windows: A1, A3, A4, A5 ok; A2 failed, I2Sovf rose in 2/47 windows (+3, +1). No cause found.
- Comeback-resume (partner answers after a drop), Tap to Auto-work, pileup skip and highlight fix not seen on air on the release build; 20 m closed. CQ sent on 20 m on the release candidate: 3.4 W, SWR 1.15.

**What can key the radio** - no new arming site; the `rearm_current` row names the resume triggers.

Commits: `v2.1.0..v2.1.1`.

### Shipped in v2.1.2 — 2026-11-26

**WSPR receives again, and "Who has heard me" keeps the whole day.**

- **WSPR works again** *(Bryan N0LUF)*. In v2.1.1 the WSPR page said "waiting for memory", then "out of memory", and heard nothing. The resizable spectrum held memory that WSPR needs. It now takes that memory only while you drag the split.
- **"Who has heard me" keeps 24 hours** *(Randy N4OPI)*. PSK Reporter answers each query with only about the last hour, so the list emptied an hour after you stopped transmitting. The Tab5 now adds each answer to what it holds. After a restart the panel says from what time its list is complete.
- **"Who has heard me" says why when no query ran**, instead of "nobody heard you".
- **Leaving WSPR puts back the radio's Max. PA voltage** *(Randy N4OPI)*. Before, the QMX stayed at the voltage WSPR set for its declared power.
- **No TX, and no "may still be transmitting" warning, when the radio is not connected** *(Randy N4OPI)*. WSPR, FT8 and RTTY skip the slot.
- **An FT8, FT4 or JS8 QSO is not logged without a received report.** If the report comes a slot late, the QSO is logged with it. If none comes within two of the other station's periods, the QSO is not logged.
- **WSPR band hop: stay on each band for 1 to 30 cycles**, set with - / + in the band hop picker and on the web page. The picker has larger text and the bands in three columns.
- **The TX CQ period is kept across a restart** and can be set on the web page.
- **Web page: changing the WSPR dial retunes the radio only while WSPR runs.**
- **ADIF log view: the list no longer goes blank after a single delete.**
- **FT8 Simulation Mode: a TX armed in simulation never keys the radio after you switch simulation off.**
- **The Tab5 retries WiFi by itself** when the WiFi chip stays silent after start-up, instead of waiting for a restart.
- **One cause of a restart when the radio is unplugged or power-cycled during a USB reconnect is fixed.**

**Known, not fixed**

- Not seen on a Tab5 for this build: a late report completing a held QSO, the Max. PA voltage restore, the skip with no radio connected, and the WiFi retry.

**What can key the radio** - the [unattended-TX inventory](https://github.com/SteffenLav/qmx-panadapter/blob/main/docs/unattended-tx-inventory.md) now lists the CW page's message send (`send_cw_text`), which was missing. It is a press or a browser request. Nothing new can key the radio.

Commits: `v2.1.1..v2.1.2`.

### Shipped in v2.2.0 — 2026-11-30

**A USB mouse and keyboard beside the QMX, FT8/FT4 band hopping, and Radio menus that never press Enter blind.**

- **USB hub: the QMX, a USB mouse and a USB keyboard on one port.** Put any USB hub on the Tab5's USB-A port, powered or not. A USB receiver never sleeps and needs no pairing, so Bluetooth can stay off. The mouse wheel tunes and scrolls, right-drag pans the spectrum, and the keyboard types in every field. Use wireless devices with a USB receiver: behind a hub a low-speed device, such as many cheap wired mice, is not detected. The idea came from Steve N9SZ's KX3 build. New chapter: [USB Hub, Mouse & Keyboard](mkdocs/guide/usb-hub.md).
- **FT8/FT4 band hopping** *(Mark N8MH)*. Tick two or more bands and the Tab5 moves between them on a UTC schedule, 1 to 30 minutes on each band. CQ, auto-answer and auto-work go with it, so it transmits on every ticked band. A QSO finishes before a hop. Stations heard on the previous band stay in the list under a separator. See [Band hopping](mkdocs/guide/ft8-tx.md#band-hopping-ft8-and-ft4-v220).
- **Radio menus never press Enter on a menu they cannot see** *(Randy N4OPI)*. An earlier session could leave the radio in its menus, and the next open then pressed Enter on whatever was selected. Closing now backs out one level at a time, from any depth. If the radio still stays in its menus, the IQ banner says so instead of pointing at the IQ Mode setting.
- **WSPR no longer runs out of memory with a tall waterfall split** *(Bryan N0LUF)*. The spectrum gives its memory to WSPR while the WSPR page is open.
- **Tap the battery for Power off or Restart.** Power off puts the radio back to receive first. Use it instead of the button on the case.
- **CQ presets follow a callsign or grid change**, also a grid from the GPS, and the Call CQ button shows the new text at once.
- **Link-up waits for each answer from the radio**, and a slow I/Q answer is checked again before the banner goes up *(Randy N4OPI)*.
- **Spots: one 10-minute age everywhere.** A spot not heard for 10 minutes goes, on the Tab5 and in the browser. A full spot store drops its oldest spot instead of refusing new ones.
- **Downloading the diagnostic log no longer spoils the copies on flash and on the SD card.**
- **The remote relay's Power-cycle QMX reports a failure when the radio never went off**, for example with no relay wired. Before, it reported success.
- **The one-time "spectrum can hold still" window is gone.** New users no longer see it. The display itself is unchanged.
- **The website shows its notes and warnings as boxes.** 100 of them on 21 pages were printed as raw text.

**Known, not fixed**

- FT8/FT4 band hopping is tested into a dummy load on two bands. A complete QSO on the air while hopping has not been seen yet.
- After the USB hub is unplugged and plugged in again, the QMX needs a power cycle, the same as after a Tab5 restart.
- Pulling a USB receiver out of the hub while the QMX runs dropped the QMX control link once in three tries. It came back by itself within about 6 seconds; audio was not affected.
- The relay's success case is not tested with a relay wired to a QMX.

**What can key the radio** - no new arming site. Band hopping moves the CQ, auto-answer and auto-work sites to every ticked band; the [unattended-TX inventory](https://github.com/SteffenLav/qmx-panadapter/blob/main/docs/unattended-tx-inventory.md) says so.

Commits: `v2.1.2..v2.2.0`.

### Shipped in v2.2.1 — 2026-12-04

**FT8 Fox/Hound and re-call fixes, the right country for a slashed call, and WSPR that reports every decode.**

- **FT8 Fox/Hound** *(Dan AD8LV)*. The Fox's two-in-one message `c1 RR73; c2 <fox> rpt` is now read as the Fox's, so a report to you inside it is recognised and the Fox's answer resolves. A station counts as a Fox only after it has sent that message. A recalled hound session keeps its hound state. In Guided mode a Fox's row is cyan with FOX in the country column.
- **Re-calls you can see and cancel** *(Dan AD8LV)*. A station dropped as busy is now also called again when it starts working someone new. Pending re-calls show on the Tab5 (**Re-call if free - tap to cancel**) and in the browser, each with the time left. **Cancel now empties the list** *(Randy N4OPI)*: before, a remembered station could be called again after a Cancel.
- **Keep calling while the station is busy** (Options, off by default) *(Dan AD8LV)*. With it on, your own pounce keeps calling every cycle until the normal timeout.
- **FT8 transmit timing** *(Randy N4OPI)*. A burst that can no longer fit its slot is not sent, and a reply that waits for the decoder is never dropped without a trace.
- **The right country for a slashed call** *(Dan AD8LV)*. `VP2V/WE9G` is Br. Virgin Is., `G0XYZ/W3` is USA and `AD8LV/P` stays USA. The map and the CQ DX check use the same rule, and a call ending in `/QRP` now gets a country.
- **WSPR reports every decode to wsprnet** *(Bryan N0LUF)*, as WSJT-X does. The rule that held back a call heard only once is gone: over 5568 decodes on the air it never caught a false one. The WSPR page shows "N calls heard".
- **The screen task no longer keeps a raised priority until the next restart** *(Mark N8MH)*. Once raised, it ran above the USB tasks, and on Mark's station every WSPR burst after that had gaps in its audio.
- **No restart loop when the Tab5 boots into the FT8 page with Simulation Mode on.** About 1 in 10 Panadapter boots could hit the same memory shortage.
- **Diagnostic download works on the WSPR page** *(Mark N8MH)*. It failed there with a bare error before.
- **The browser says "waiting for the spectrum"** when no spectrum has arrived for 2 seconds *(Mark N8MH)*.
- **rigctld no longer floods the diagnostic log** when a logger such as WaveLogGate polls it *(Dan AD8LV)*.
- **Docs:** the FT8 chapters match the current behaviour (busy stations, re-calls, columns), and Chrome's "Insecure download blocked" for a download from the Tab5 is explained: choose **Keep**.

**Known, not fixed**

- The two transmit-timing guards have not been triggered on a Tab5. On a busy 20 m band all 10 test bursts went out on time and one QSO completed.
- The country rule for slashed calls is tested off the device; a live slashed call has not been seen on a Tab5 yet.

**What can key the radio** - no new arming site. A re-call can now also follow a station that starts working someone new, and Cancel clears every pending re-call; the [unattended-TX inventory](https://github.com/SteffenLav/qmx-panadapter/blob/main/docs/unattended-tx-inventory.md) says so.

Commits: `v2.2.0..v2.2.1`.

### Shipped in v2.3.0 — 2026-12-06

**An FT8 Roster for DXCC, States and LoTW users, and a rebuilt FT8 Options window.**

- **FT8/FT4 Roster** *(Dan AD8LV)*. The COUNTRY cell now shows the DXCC state of each station, on the Tab5 and in the browser: **magenta** for a new entity, **orange** text for new on this band, **white** for worked, **grey** for confirmed. It is always on. See [Roster](mkdocs/guide/ft8-rx.md#roster-v230).
- **Roster window**: FT8 page → **Options** → **Roster**. All of it is off by default.
    - **Only wanted entities**, where *wanted* is a new entity or one not confirmed, counted over all bands or per band. **Also new calls** adds any call you have never worked.
    - **LoTW users only** hides a station that has not uploaded to LoTW in the last 6 months. A new entity or a new band is always let through, so a DXpedition that never uploads still shows. The list comes from ARRL once a day, only while the box is ticked.
    - **RR73 counts as CQ**: with *Show only CQ callers*, a station that just signed off shows too.
    - **Chase States/provinces** in US, CA, AU, JA, RU, CN, MX and DE. A new State in a worked entity gets a teal cell and its code, for example `USA TX`. The State comes from the call, the grid, your log, callook.info (US) and HamQTH (US, Russia, with your own free login).
    - A summary shows how many entities you have worked and confirmed, and the state of each download.
    - The station you are working and anyone calling you are never hidden.
- **Confirmations** come from your LoTW QSL report or a logger's ADIF export, loaded in the browser under **QSO Logs → DXCC confirmations ↑**, or from your own **Wavelog** server, read at start and every 6 hours. LoTW and paper QSLs count; eQSL counts only if you say so. Only a table of entities is kept on the Tab5, not the file.
- **The FT8 Options window is rebuilt.** It fills the screen: the four include and exclude filters at the top, Save, Cancel, Sync Time and Roster beside them, and the options in three columns of five rows. See [FT8 Options](mkdocs/guide/ft8-rx.md#3-ft8-options).
- **JS8 ignores the roster filters.** JS8 stations seldom send CQ, so the filters emptied the Stations list. The COUNTRY colours and *Hide worked-before* stay.
- **An answer to your CQ found by the second decode pass is answered** *(Dan AD8LV)*. Before, only a re-call followed such a decode. The reply goes out one slot later than for a first-pass decode. A nonstandard call shown as `<...>` in such a decode now resolves.
- **A resumed partner is called in the right slot** *(Dan AD8LV)*: opposite to the slot they were last heard in, not the one saved when they were dropped.
- **The more specific prefix names the country** *(Dan AD8LV)*. EC6DX is Balearic Is., KG4ABC stays USA, T32 is E. Kiribati, and IT9 is Italy (Sicily is not a DXCC entity). 9W is West Malaysia.
- **A browser action the Tab5 could not take now says so** *(Dan AD8LV)*. 16 of 20 browser zooms were dropped while the answer said ok. Zoom is now queued and always applied; help, drawer and the other display actions answer `ok:false` when refused.
- **Browser Tune works while the display is busy.** Before, every press could answer "display busy - press again".
- **A long press on BW in the browser zero-beats**, as on the Tab5.
- **The band-plan slider grabs anywhere on its strip.** A drag at the bottom of the strip moved the spectrum cursor and retuned instead.
- **WSPR band hopping sends on every band** *(Mark N8MH)*. With some stay and TX settings every burst after the first went out on the same band.
- **Only the FT8 page hops** *(Mark N8MH)*. A page change at the wrong moment let an FT8 hop retune the radio under the WSPR page.
- **RTTY opens on the panadapter's band** *(Mark N8MH)*, not the band of the page you just left.
- **The browser shows "paused"** during a diagnostic download, not a red "reconnecting" *(Mark N8MH)*.

**Known, not fixed**

- The Wavelog pull and the HamQTH lookup are built but have not run against a real Wavelog server or a HamQTH account here.
- An answer found by the second decode pass, and a resume that changes slot, have not happened on the air yet.

**What can key the radio** - no new arming site. An answer from the second decode pass joins the existing pile-up, which the [unattended-TX inventory](https://github.com/SteffenLav/qmx-panadapter/blob/main/docs/unattended-tx-inventory.md) already covers.

Commits: `v2.2.1..v2.3.0`.

### Shipped in v2.4.0 — 2026-12-19

**New modes, new tools for portable activation, voice messages and a rebuilt Web Radio.**

**A new mode picker**

- **All 12 modes on one screen.** Swipe in from the left edge, tap the left grip, or tap the **MODE:** title of a page, and a wall of tiles opens: one tile per mode, in four colour groups (Operate, Weak signal, Keyboard text, Pictures and charts). One tap opens the mode. A gold dot marks the page you came from. The browser has the same board: click the **MODE:** heading.

**New modes**

- **PSK31 and PSK63**: receive, transmit and log contacts on the digital-text page.
- **Olivia**: receive, transmit, a mode picker, and logging.
- **SSTV**: receive Martin, Scottie and Robot 36. Send a generated card or a picture of your own (14 MHz and up). A gallery keeps the pictures.
- **WeFax**: receive weather charts, with a station list and slant correction.
- **NavTex**: receive maritime messages on 4209.5 kHz, with channel buttons and a message list.

**Portable activation and spots**

- **Activation window**: one button per kind of place (20 kinds: parks, summits, castles, nature reserves and more), with matching list filters and sortable columns. Close, Self-spot and Start sit together.
- **Places nearby**: lists the activation places around your grid square, with distance. The list is stored on the SD card per grid square, so it works with no internet. **Delete** removes a stored grid. **Make mine** sets a stored grid as your own.
- **On air now**: the activators spotted in the last 30 minutes. A tap tunes the radio to the station.
- **Self-spot**: post your own POTA activation as a spot from the Activation window, from the Tab5 or the browser.
- **Spot alerts**: enter up to 16 calls or prefixes. You get an alert (no sound) when one of them is spotted or heard.
- **NCDXF beacons on the spot map**: a new **BCN** tab shows the five beacons that are on air now. A tap on a band tunes the radio to the beacon. A **Beacons** box (off by default) draws all 18 beacon sites on the map.
- **Grey line on the spot map**: the night side of the world map is shaded, so you can see where the day/night boundary lies.
- **SelfSpotter owns the board while it is open**: the speaker steps aside so the spot feeds can run. It comes back when you leave.

**Web Radio**

- **It plays only while its window is open.** Closing the window stops the stream.
- **Two-column window**: search, genres, volume and favourites on the left; now playing and a taller station list on the right.
- **Ten genre buttons** and **six favourite tiles**.
- **More stations found**: the list covers both countries when your grid square is near a border, and it includes stations that carry no position.
- **Search runs when you press the keyboard check mark**, and ignores accents.
- **320 kbps streams play.**

**Other features**

- **Four SSB voice messages** (CQ, Report, QRZ, 73). You record them on the browser page. SEND plays one to the radio, from the Tab5 or the browser.
- **FT8/FT4 waterfall**: the last two cycles, on the FT8 page and in the tone picker. Your TX tone is marked.
- **FT8/FT4 shows two counts**: the stations decoded in the last cycle, and the stations in the list *(Randy N4OPI)*.
- **WSJT-X UDP output**: sends your decodes and logged QSOs to a program on a PC, such as GridTracker or JTAlert. You set the PC address and port in the drawer.
- **RX audio recorder**: records the received audio to a WAV file on the SD card.
- **WSPR reports every decode to PSK Reporter**, not only to WSPRnet.
- **Hold band** and **Next band** buttons for FT8/FT4 and WSPR band hopping. Hold stays on the band. Next goes at the next slot *(Mark N8MH)*.
- **Radio menus no longer time out and no longer refuse a key.** Use a dummy load when you run a tool that transmits.
- **CW page**: a Clear button for the decoded text *(Mark N8MH)*, a keyboard send speed that is separate from the paddle speed, and a reference button that reads **Ref:** because it holds SOTA, WWFF and other references too.
- **Name, QTH and Remarks** fields in the Tab5 log window.
- **Drawer order**: Activation, Log, Callsign and grid square, Web Radio.
- **Browser pages and controls** for the new modes, Self-spot, Places nearby, On air now and WSJT-X UDP.

**Fixes: transmit and decode**

- **A tone move during an FT8 QSO** now applies to the report it was made for. Before, the first message after the move still used the old tone.
- **Transmit audio is keyed again** when the radio drops back to receive.
- **WSPR shows SWR TRIP on the TX button** and a tap clears it *(Bryan N0LUF, Mark N8MH)*. Before, the page counted down while every transmission was refused.
- **WSPR no longer decodes your own second burst** *(Bryan N0LUF)*. It no longer shows a false dial mismatch after a hop *(Mark N8MH)* and repaints the spot list after TX.
- **With no radio connected, FT8 and WSPR say "no radio"** instead of counting down *(Mark N8MH)*.
- **SSTV finds the sync pulse again** after the audio drops out, and ends the picture when the signal goes.

**Fixes: USB, radio and stability**

- **Receive audio restarts** by itself if the stream stops *(Mark N8MH)*.
- **CAT recovers** after a USB transfer error, without a restart *(Mark N8MH)*.
- **The radio is set to 2 USB serial ports** when it connects, which the radio menus need.
- **CAT polling pauses** while a radio menu is open, so the menu does not compete with it.
- **More free internal memory**: buffers that are not time-critical moved to PSRAM.
- **The update window no longer opens by itself** from a false touch at the bottom edge of the screen.

**Fixes: display, browser and logging**

- **USA, Alaska or Hawaii is picked from the grid square**, so a station in Alaska is not shown as California.
- **The spot lane shows only spots on the displayed band.**
- **The FT8 list keeps the last good table** when the browser read times out. Before, the list went blank for one refresh.
- **A large tune re-frames a still display**: when the new frequency lies outside the frozen view, the view moves to it.
- **A mouse that reports a keyboard** no longer hides the on-screen keyboard *(Peter WK8S)*.
- **No text selection on touch screens** in the browser.
- **The Flat Spectrum keyboard shortcut is saved**, as the drawer and the browser do. The F key does nothing while you type.
- **The diagnostic log is saved to the SD card** at boot.

**Built, not proven on air**

- PSK31, PSK63 and Olivia transmit: no distant station has confirmed copy.
- NavTex has not decoded a real message here.
- Self-spot has not run against the real POTA service.
- WSJT-X UDP has not run against GridTracker or JTAlert.
- The Wavelog live link has not run against a real Wavelog server.
- Voice messages: level and quality on air are not judged.

**What can key the radio** - SSTV adds two arming sites, the Tab5 panel and the browser. Each sends one picture after you press the button. Voice messages send on the SEND button only. See the [unattended-TX inventory](https://github.com/SteffenLav/qmx-panadapter/blob/main/docs/unattended-tx-inventory.md).

Commits: `v2.3.0..v2.4.0`.
