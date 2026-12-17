# F05 DeepCW decoder: OFF until the model runs on esp-dl (2026-12-17). With it ON the
# image carries esp-dl (+14 KB internal .bss: two attention tile buffers and the dual-core
# worker stacks) and cw_deep_fe (+6 KB), which took internal free RAM at boot from 42-46 KB
# to 14 KB, ran it to 0 after about 75 min and made FT8 lose decodes (T246). The model also
# fails on the device (Conv group=64 unsupported). Turn on with -DQMX_CW_DEEP=ON.
# cw_deep.lf moves the esp-dl attention tile buffers (8.4 KB) and the front-end tables (6 KB)
# from internal .bss to PSRAM. The worker task stacks stay internal (a PSRAM task stack is
# unsafe while flash is written).
option(QMX_CW_DEEP "Build the F05 DeepCW decoder (esp-dl)" OFF)
if(QMX_CW_DEEP)
    set(CW_DEEP_SRCS "feat/cw_deep.cpp" "feat/cw_deep_fe.c" "feat/cw_deep_ctc.c" "feat/cw_deep_iq.c")
    set(CW_DEEP_EMBED "../tools/models/cw_int8.espdl")
    set(CW_DEEP_LF "cw_deep.lf")
else()
    set(CW_DEEP_SRCS "")
    set(CW_DEEP_EMBED "")
    set(CW_DEEP_LF "")
endif()

idf_component_register(
    LDFRAGMENTS ${CW_DEEP_LF}
    SRCS
        "main.c"
        "cw_decode.c"
        "rtty_baudot.c"
        "rtty_demod.c"
        "rtty_auto.c"
        "rtty_rx.c"
        "feat/sunline.c"
        "feat/rx_rec.c"
        "feat/voice_tx.c"
        ${CW_DEEP_SRCS}
        "ui/voice_view.c"
        "feat/psk31.c"
        "feat/psk31_mode.c"
        "feat/psk31_tx_core.c"
        "feat/psk31_tx.c"
        "feat/olivia.c"
        "feat/olivia_mode.c"
        "feat/navtex.c"
        "feat/navtex_mode.c"
        "feat/navtex_msg.c"
        "feat/wefax.c"
        "feat/wefax_mode.c"
        "feat/wefax_rx.c"
        "ui/wefax_view.c"
        "feat/sstv.c"
        "feat/sstv_mode.c"
        "feat/sstv_rx.c"
        "feat/sstv_enc.c"
        "feat/sstv_tx.c"
        "ui/sstv_view.c"
        "ui/pic_gallery.c"
        "net/web_pic.c"
        "ui/navtex_view.c"
        "rtty_tx.c"
        "rtty_tx_core.c"
        "rtty_qso.c"
        "rtty_log.c"
        "cw_txq.c"
        "cw_speed.c"
        "display/display.c"
        "ui/ui.c"
        "ui/ui_clock.c"
        "ui/spots_lane.c"
        "ui/help_topics.c"
        "ui/help_triage.c"
        "ui/wifi_config.c"
        "ui/tune_modal.c"
        "ui/power_cal_modal.c"
        "ui/ota_modal.c"
        "net/net_quiet.c"
        "net/bg_feed_gate.c"
        "ui/activation_modal.c"
        "ui/audio_modal.c"
        "ui/identity_config.c"
        "ui/onboarding.c"
        "ui/memory_modal.c"
        "ui/ui_mode.c"
        "ui/ft8_screen.c"
        "ui/ft8_screen_view.c"
        "ui/ft8_wf.c"
        "ui/cw_screen_view.c"
        "ui/virtual_touch.c"
        "ui/rtty_screen_view.c"
        "ui/rtty_log_modal.c"
        "ui/ui_drag.c"
        "cw_qso.c"
        "cw_callsign.c"
        "ui/wspr_screen_view.c"
        "ui/band_hop_picker.c"
        "ui/ft8_tx_modal.c"
        "ui/ft8_cq_modal.c"
        "ui/ft8_filter_modal.c"
        "ui/ft8_roster_modal.c"
        "ui/js8_text_modal.c"
        "ui/places_area_modal.c" "ui/font_ui_icons_28.c" "ui/font_ui_icons_48.c" "ui/type_rail.c"
        "ui/js8_macro_modal.c"
        "ui/webradio_modal.c"
        "ui/manual_log_modal.c"
        "ui/sched_modal.c"
        "ui/ft8_time_modal.c"
        "ui/archive_adopt_modal.c"
        "ui/date_confirm_modal.c"
        "ui/ft8_tone_modal.c"
        "ui/adif_view_modal.c"
        "ui/ft8_pileup_modal.c"
        "ui/resource_mgmt_modal.c"
        "ui/reader_view.c"
        "ui/spot_map_view.c"
        "ui/gps_page.c"
        "ui/js8_page.c"
        "util/gps_autogrid.c"
        "util/mic_probe.c"
        "ui/gps_status_view.c"
        "ui/qmx_term_view.c"
        "ui/font_qmx_mono_25.c"
        "ui/font_ui_latin_20.c"
        "ui/font_ui_latin_24.c"
        "ui/font_ui_latin_28.c"
        "ui/font_ui_pm_72.c"
        "ui/reader_diagram.c"
        "ui/watermark_img.c"
        "util/status.c"
        "util/maidenhead.c"
    "util/db_gridlines.c"
    "util/pan_view.c"
    "util/spiffs_guard.c"
    "util/hid_rotate.c"
    "util/wf_shift.c"
    "util/qmx_prompt_gate.c"
    "util/hosted_watchdog.c"
    "util/cat_restore.c"
    "util/freq_gridlines.c"
    "ft8_slot_gate.c"
    "util/net_guard.c"
    "util/net_ifaddr.c"
    "util/ip_guard.c"
    "util/sock_probe.c"
    "util/heap_watch.c"
    "util/sock_owners.c"
    "util/ansi_term.c"
    "util/webaudio_codec.c"
        "util/bandplan.c"
        "util/dxcc.c"
        "util/country.c"
        "util/country_shorten.c"
        "util/battery.c"
        "util/ina226.c"
        "util/bsp_info.c"
        "util/diag_log.c"
        "util/panic_hook.c"
        "util/psram_task.c"
        "util/usb_patch_counters.c"
        "util/sdio_ready.c"
        "util/factory_reset.c"
"util/usb_replug.c"
        "util/cpu_stats.c"
        "util/gpio_relay.c"
        "util/dma_owners.c"   # TEMP INSTRUMENT #283 - delete with the diagnosis
        "util/task_stacks.c"  # on-demand stack headroom - /api/cmd {"action":"stacks"}
        "adif/adif_check.c"   # #263 "check my log" - portable, host-tested
        "adif/adif_rotate.c"  # QSO log rotation to the card - portable, host-tested (tools/spiffs_host/rot.c)
        "util/format_freq.c"  # #302 one frequency format, portable
        "cat/cat.c"
        "cat/cat_keying_cmds.c"  # T64 does runtime CAT text key? host-tested
        "audio/audio.c"
        "audio/rx_audio.c"
        "audio/line_in.c"
        "dsp/dsp.c"
    "dsp/sb_tune.c"
        "dsp/iq_balance.c"
        "dsp/spur_map.c"
        "render/render.c"
        "render/render_waterfall.c"
        "screenshot/screenshot.c"
        "storage/settings.c"
        "storage/config_io.c"
        "storage/mem_channels.c"
        "storage/sd_archive.c"
        "storage/sd_io_buf.c"
        "wifi/wifi.c"
        "util/usb_shutdown.c"
        "net/mdns_svc.c"
        "net/webserver.c"
        "net/webserver_ws.c"
        "net/filebrowser.c"
        "usb_hid_mouse.c"
        "net/rigctld_server.c"
        "net/reader_net.c"
        "net/manual_embed.c"
        "net/update_check.c"
        "net/ota_update.c"
        "qmx_term.c"
        "ft8_test.c"
        "ft8_subtract.c"
        "ft8_wsjtx.c"
        "js8_chat.c"
        "js8_submode.c"
        "js8_alt.c"
        "js8_ftx.c"
        "js8_target.c"
        "ft8_tx.c"
        "ft8_hash.c"
        "ft8_msg_guard.c"
        "ft8_status.c"
        "ft8_qso.c"
        "ft8_recent.c"
        "ft8_rcvd_hold.c"
        "ft8_hop.c"
        "ft8_pileup.c"
        "ft8_greylist.c"
        "net/pskreporter.c"
        "feat/wsjtx_msg.c"
        "feat/wsjtx_udp.c"
        "ui/wsjtx_udp_modal.c"
        "net/wsprnet.c"
        "feat/spot_match.c"
        "feat/spot_alert.c"
        "feat/self_spot_msg.c"
        "feat/self_spot.c"
        "feat/places_core.c"
        "feat/places.c"
        "ui/field_list_view.c"
        "net/web_activation.c"
        "net/spots.c"
        "net/spot_sig.c"
        "ft8_hound.c"
        "ft8_dxped.c"
        "net/psk_rx.c"
        "hid_cursor.c"
        "bt_hid_mouse.c"
        "hid_report_map.c"
        "hid_keycode.c"
        "net/qrz_coords.c"
        "net/state_parse.c"
        "net/state_lookup.c"
        "net/pskr_self.c"
        "net/wspr_self.c"
        "net/band_conditions.c"
        "util/geo_coords.c"
        "util/world_map_data.c"
        "ft8_robot.c"
        "ft8_directed_cq.c"
        "tx_band_guard.c"
        "tx_subnet.c"
        "ft8_sim.c"
        "js8_sim.c"
        "audio/webradio.c"
        # minimp3 (CC0) instantiated once, and the only place its
        # memory placement is decided. See the file for why.
        "audio/minimp3_impl.c"
        "net/radio_browser.c"
        "wspr_proto.c"
        "wspr_fano.c"
        "wspr_decode.c"
        "wspr_subtract.c"
        "wspr_tx.c"
        "wspr_selftest.c"
        "wspr_spots.c"
        "wspr_rx.c"
        "wspr_sched.c"
        "wspr_wav.c"
        "wspr_sim.c"
        "adif/adif_log.c"
        "adif/award_idx.c"
        "adif/subdiv.c"
        "adif/award.c"
        "adif/lotw_act.c"
        "adif/lotw_act_fetch.c"
        "adif/wavelog_parse.c"
        "adif/wavelog_pull.c"
        "adif/qrz_upload.c"
        "adif/eqsl_upload.c"
        "adif/cloudlog_upload.c"
        "adif/wavelog_radio.c"
        "adif/wavelog_radio_task.c"
        "adif/lotw_tq8.c"
        "adif/lotw_upload.c"
        "rtc/rtc.c"
        "time_sync/time_sync.c"
        "unit_gps/nmea_parse.c"
        "unit_gps/unit_gps.c"
        "keyboard/tab5_keyboard.c"
    INCLUDE_DIRS
        "."
        "display"
        "ui"
        "util"
        "cat"
        "audio"
        "dsp"
        "render"
        "screenshot"
        "storage"
        "wifi"
        "net"
        "rtc"
        "time_sync"
        "unit_gps"
        "adif"
        "keyboard"
        "feat"
    REQUIRES
        esp_lcd
        esp_timer
        driver
        usb
        lvgl__lvgl
        m5stack_tab5
        espressif__esp_lcd_touch
        espressif__usb_host_cdc_acm
        espressif__usb_host_uac
        espressif__esp-dsp
        nvs_flash
        esp_wifi
        esp_netif
        esp_event
        lwip
        esp_http_server
        esp_http_client
        esp_https_ota   # #218 one-tap update
        app_update      # #218 esp_ota_ops / rollback
        espressif__mdns
        mbedtls
        json
        ft8_lib
        minimp3       # vendored CC0 MP3 decoder - components/minimp3
        spiffs
        bt            # NimBLE host for the BLE mouse (controller is on the C6)
        esp_hid
        mqtt          # net/pskr_self.c - live PSK Reporter self-spotting
    PRIV_REQUIRES
        esp_app_format
        fatfs
    EMBED_FILES
        # F05 DeepCW model, int8 (393 KB), only with QMX_CW_DEEP. Embedded, not on the SD
        # card: many units have no card.
        ${CW_DEEP_EMBED}
        "net/www/forge.min.js.gz"
        # T18 web noise reduction: RNNoise v0.1.1 as WASM, run by the browser.
        # Built by tools/build_rnnoise_wasm.sh and committed. 141 KB.
        "net/www/rnnoise.wasm.gz"
        # User manual, built into the binary so it is available with no WiFi, no
        # SD card and no download - and can never document a different firmware
        # version than the one running. Regenerated by tools/pack_manual.py, which
        # mkdocs_reader_export.py runs during `mkdocs build`; committed so the
        # firmware build needs no Python/mkdocs of its own. ~356 KB (deflated) of an 8 MB app
        # partition, and zero SPIFFS. See net/manual_embed.h.
        "manual.bin"
)

# The WSJT-X port on the Tab5: the PIECE path only (ft8b on ft8_lib's failed
# candidates, see FT8_WSX_PIECES in ft8_test.c). The full port does not fit
# the Tab5 (24.7 MB). ft8_test.c never sees FT8_DECODER_WSJTX here - that
# define switches the whole decoder, and only a host build that runs the full
# port sets it.
set_source_files_properties(ft8_wsjtx.c
    PROPERTIES COMPILE_DEFINITIONS "FT8_DECODER_WSJTX=1;WSX_PIECE_ONLY=1")

# ---------------------------------------------------------------------------
# The web page is COMPRESSED AT BUILD TIME (#229).
#
# It was embedded raw and served raw - 263 KB of HTML+JS with
# `Cache-Control: no-store`, so every visit re-downloaded all of it. That is
# fine over Ethernet and hopeless here: this board's WiFi is esp_hosted over
# SDIO to a C6 co-processor, the live spectrum WebSocket holds 1026 B x 10 fps
# = 10.0 KB/s of it continuously, and MEASURED total capacity was ~12.7 KB/s.
# The page therefore got 2.7 KB/s and took ~95 SECONDS to load, which reads as
# "the web UI is unreachable" - reported from two different PCs on 2026-08-21,
# and it has been getting worse every release as the page grew.
#
# gzip -9 takes it 263 KB -> 83 KB (3.2x). Together with the WS pause and the
# ETag in webserver.c's root_handler, a load goes ~95 s -> ~6 s, and a repeat
# visit to unchanged firmware costs one 304.
#
# GENERATED, never committed. `main/manual.bin` is the cautionary tale: a
# committed derived artifact that shipped stale in v1.8.8 because its
# regeneration ran after the tag. This cannot go stale - CMake rebuilds it
# whenever index.html is newer, and the build fails if it cannot.
set(WWW_SRC "${CMAKE_CURRENT_SOURCE_DIR}/net/www/index.html")
set(WWW_GZ  "${CMAKE_CURRENT_BINARY_DIR}/index.html.gz")
set(WWW_STRIPPED "${CMAKE_CURRENT_BINARY_DIR}/index.stripped.html")
# T242 (2026-12-17): the embedded copy has its comment-only lines removed
# (gz 300 KB -> 145 KB). The source keeps every comment. See the tool's header
# for what it removes and the three checks that fail the build.
add_custom_command(
    OUTPUT  "${WWW_GZ}"
    COMMAND ${CMAKE_COMMAND} -E echo "Compressing web UI..."
    COMMAND "${python}" -I "${CMAKE_CURRENT_SOURCE_DIR}/../tools/strip_web_comments.py"
            "${WWW_SRC}" "${WWW_STRIPPED}"
    COMMAND "${python}" "${CMAKE_CURRENT_SOURCE_DIR}/../tools/gzip_asset.py"
            "${WWW_STRIPPED}" "${WWW_GZ}"
    DEPENDS "${WWW_SRC}" "${CMAKE_CURRENT_SOURCE_DIR}/../tools/gzip_asset.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/../tools/strip_web_comments.py"
    COMMENT "gzip index.html -> index.html.gz"
    VERBATIM
)
add_custom_target(www_gz DEPENDS "${WWW_GZ}")
add_dependencies(${COMPONENT_LIB} www_gz)
target_add_binary_data(${COMPONENT_LIB} "${WWW_GZ}" BINARY)

# Route LVGL's 256 KB builtin tlsf pool from internal SRAM BSS to PSRAM.
# LV_MEM_POOL_ALLOC is defined in lv_pool_shim.h and force-included into
# every LVGL translation unit so lv_mem_core_builtin.c uses it instead of
# the static work_mem_int[] BSS array.  This returns ~256 KB to IDF's
# internal heap without changing the tlsf allocator or touching Kconfig.
idf_component_get_property(lvgl_lib lvgl__lvgl COMPONENT_LIB)
target_compile_options(${lvgl_lib} PRIVATE
    "-include${CMAKE_CURRENT_SOURCE_DIR}/util/lv_pool_shim.h"
)
# ---------------------------------------------------------------------------
# Refuse to build with a standing patch missing (TODO #181).
#
# Six patches live OUTSIDE version control - three in git-ignored
# managed_components/, three in the pinned ESP-IDF install tree - so a clean
# fetch, an `idf.py fullclean`, a dependency refresh or an IDF reinstall removes
# them silently. The binary then builds perfectly and fails on hardware in a way
# that reads as a hardware fault: on 2026-08-17 three of them were missing and
# WiFi died within ~4 minutes of every boot, which cost an evening and two wrong
# hypotheses before anyone checked. See TODO #180.
#
# PRE_BUILD on the component lib, not configure-time: a patch can vanish after
# CMake has run, and this must catch that too. The check is a few file reads.
add_custom_command(
    TARGET ${COMPONENT_LIB} PRE_BUILD
    COMMAND ${CMAKE_COMMAND} -E env "IDF_PATH=$ENV{IDF_PATH}"
            ${PYTHON} "${CMAKE_CURRENT_SOURCE_DIR}/../tools/check_patches.py"
            --build-dir "${CMAKE_BINARY_DIR}"
    COMMENT "Checking standing patches (managed_components + IDF tree)"
    VERBATIM
)

# Refuse to build a firmware that can put RF out without checking the band.
#
# Transmitting out of band is the operator's licence on the line, not a
# cosmetic defect - his words, 2026-10-21: "TX'ing out of band no matter what
# mode is a legal thing that potentially can fall back on my shoulders if not
# prohibited by my device". The six sites that exist today are guarded; this is
# about the seventh, the one added next year. A comment claiming completeness
# would rot exactly as the standing-patch count and the unattended-TX count
# both did, so the authority is a script. See tools/check_tx_guard.py for what
# counts as a keying site and how a genuine exemption is recorded.
add_custom_command(
    TARGET ${COMPONENT_LIB} PRE_BUILD
    COMMAND ${PYTHON} "${CMAKE_CURRENT_SOURCE_DIR}/../tools/check_tx_guard.py"
    COMMENT "Checking every transmit path passes the band guard"
    VERBATIM
)

# T228: a settings copy on a task stack is 4376 bytes. Refuse it at build time.
add_custom_command(
    TARGET ${COMPONENT_LIB} PRE_BUILD
    COMMAND ${PYTHON} "${CMAKE_CURRENT_SOURCE_DIR}/../tools/check_settings_stack.py"
    COMMENT "Checking no settings copy is on a task stack"
    VERBATIM
)

# Refuse to build if a PSRAM-stack task can leak its stack: vTaskDelete() on a
# psram_task_create*() task frees nothing (psram_task.h, #279). 2026-11-11:
# six tasks did it, one of them 16 KB on every WSPR visit. The rule had been in
# the header for months; tools/check_psram_tasks.py is the authority now.
add_custom_command(
    TARGET ${COMPONENT_LIB} PRE_BUILD
    COMMAND ${PYTHON} "${CMAKE_CURRENT_SOURCE_DIR}/../tools/check_psram_tasks.py"
    COMMENT "Checking no PSRAM-stack task ends with vTaskDelete"
    VERBATIM
)

# Refuse to build settings.c with two settings sharing one dirty bit.
#
# The indices are hand-written #defines, so two features developed on separate
# branches WILL eventually pick the same free number - and the merge is silent:
# both defines survive, the compiler is happy, nothing complains at runtime.
# That already happened once (DIRTY_WSPR_DIAL and DIRTY_DRAWER_EXPERT both at
# 97 after merging feat/wspr-page with main). A collision is mostly a wasted
# NVS write until one of the bits joins s_config_export_bits, at which point an
# unrelated setting starts triggering the microSD config mirror - which is the
# failure CLAUDE.md documents as killing WiFi. Latent, therefore build-checked.
add_custom_command(
    TARGET ${COMPONENT_LIB} PRE_BUILD
    COMMAND ${PYTHON} "${CMAKE_CURRENT_SOURCE_DIR}/../tools/check_dirty_bits.py"
    COMMENT "Checking settings dirty-bit indices are unique"
    VERBATIM
)

# Refuse to build a T138 breadcrumb that is not balanced by its exit.
#
# panic_hook_crumb_enter() stamps RTC no-init RAM and the exit clears it. A
# crumb still there at the next boot MEANS "the reset happened inside that
# stretch", so a missing exit does not fail quietly - it makes the instrument
# report a cache-off reset on every healthy boot, and its depth counter then
# stops every later crumb from being recorded too. This project has already
# lost a session to an instrument that returned confident wrong numbers.
add_custom_command(
    TARGET ${COMPONENT_LIB} PRE_BUILD
    COMMAND ${PYTHON} "${CMAKE_CURRENT_SOURCE_DIR}/../tools/check_crumbs.py"
    COMMENT "Checking T138 breadcrumbs are balanced"
    VERBATIM
)

# Refuse to build a drawer whose section ids are not unique and in range.
#
# s_drawer_sections[] / _y[] / _h[] in ui.c are indexed BY the DRAWER_SEC_* id,
# and the ids are hand-written #defines - the same shape as the dirty bits
# above, with the same two failures. Out of range overruns all three arrays:
# DRAWER_SEC_REBOOT went in as 46 against a bound of 46 and LVGL died minutes
# later on a garbage object pointer. Duplicate is invisible to the
# _Static_asserts in ui.c, because both ids are in range: DRAWER_SEC_CWSIM
# went in as 22, which DRAWER_SEC_QMXVOL already held, and on the CW page the
# second build silently took the slot.
add_custom_command(
    TARGET ${COMPONENT_LIB} PRE_BUILD
    COMMAND ${PYTHON} "${CMAKE_CURRENT_SOURCE_DIR}/../tools/check_drawer_sections.py"
    COMMENT "Checking drawer section ids are unique and in range"
    VERBATIM
)

# Refuse to build a web UI whose JavaScript does not parse (TODO #183).
#
# v1.8.5 shipped with one unterminated string literal, which stops the ENTIRE
# inline script running: the page draws its controls and then does nothing - no
# spectrum, no buttons, "disconnected" in red. Two users reported it within hours.
# `node --check` finds that in ~50 ms. The C compiler catches this class of mistake
# in firmware sources; nothing caught it in HTML, because this build has no other
# reason to parse it.
#
# Skips (does not fail) when node is absent, so a machine without it can still
# build; the release machine has it, which is where it matters.
add_custom_command(
    TARGET ${COMPONENT_LIB} PRE_BUILD
    COMMAND ${PYTHON} "${CMAKE_CURRENT_SOURCE_DIR}/../tools/check_web.py"
    COMMENT "Checking web UI JavaScript parses"
    VERBATIM
)

# #117: carry a crash across the reboot so the diag log can report it.
#
# Panics never reach diag_log's vprintf hook, so a field crash left NOTHING on
# the device - verified across /api/log/saved, the SD log and a 5 MB SD archive,
# all of which held zero asserts. Wrapping esp_panic_handler lets us stash a
# small record in RTC no-init RAM before the real handler reboots; the next boot
# logs it through the ordinary path. See main/util/panic_hook.c.
#
# ⚠ The wrap MUST be on the final link, not on this component alone - the linker
# only rewrites calls it resolves at link time.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")

# F05: esp-dl runs the DeepCW model. Compile-time operator stripping keeps esp-dl at
# about 270 KB instead of 1.8 MB; the strip needs the model at build time, and the
# model itself is embedded too (EMBED_FILES above). The strip declaration stays even
# with QMX_CW_DEEP off: CONFIG_ESPDL_COMPILE_STRIP refuses a build with none. Nothing
# calls esp-dl then, so the linker drops its objects.
idf_component_get_property(espdl_dir espressif__esp-dl COMPONENT_DIR)
include(${espdl_dir}/cmake/strip.cmake)
esp_dl_strip_add(${CMAKE_CURRENT_SOURCE_DIR}/../tools/models/cw_int8.espdl)
if(QMX_CW_DEEP)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE QMX_CW_DEEP=1)
endif()
