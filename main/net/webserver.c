#include "feat/rx_rec.h"
#ifdef QMX_CW_DEEP
#include "feat/cw_deep.h"
#endif
#include "feat/places.h"
#include "adif_log.h"     // ADIF_BENCH_FILL
#if ADIF_BENCH_FILL
#include "esp_spiffs.h"
#include "spiffs_guard.h"
#include <unistd.h>
#endif
#include "webserver.h"
#include "feat/spot_alert.h"
#include "wsjtx_udp.h"
#include "feat/self_spot.h"
#include "util/mem_ledger.h"   // DMA-pool bracket, 2026-10-04
#include "webserver_ws.h"
#include "net/update_check.h"   // #218
#include "net/ota_update.h"     // #218
#include "filebrowser.h"      // filebrowser_register - microSD web file browser

#include <sys/time.h>         // gettimeofday - the FT8 slot clock in /api/status

#include "esp_http_server.h"
#include "esp_log.h"
#include "nvs.h"
#include "cJSON.h"
#include "virtual_touch.h"

#include "status.h"           // status_battery_display_level
#include "battery.h"          // battery_get_level, battery_is_charging
#include "util/status.h"      // status_charge_limit_active
#include "wifi.h"             // wifi_get_ssid, wifi_get_rssi_dbm, wifi_get_ip
#include "cat.h"
#include "cw_decode.h"              // cat_get_frequency, cat_get_band_list, cat_set_*
#include "ui.h"
#include "audio.h"          // audio_ring_backlog_pairs - spectrum staleness               // ui_get_*, ui_set_zoom
#include "line_in.h"        // running state, live gain and the level meter
#include "qmx_term.h"         // /api/term
#include "ui/qmx_term_view.h" // the dev "term_view" action
#include "ui/gps_status_view.h" // the dev "gps_view" action
#include "ft8_screen_view.h"  // ft8_screen_view_is_active
#include "ui/ft8_wf.h"        // GET /api/wf
#include "cw_screen_view.h"   // cw_screen_view_request_send, cw_screen_view_last_sent
#include "ui_mode.h"          // ui_mode_get (CW page reports screen:"cw")
#include "cw_qso.h"           // the CW page's station, for cw_tx and cw_adopt
#include "js8_chat.h"      // the JS8 conversation store, reported in /api/status
#include "js8_submode.h"   // the submode table and the one refusal rule
#include "js8_alt.h"       // T132 alternate-submode decode (RX only)
#include "ui/js8_page.h"   // the conversation grid, composed for /api/js8
#include "ft8_tx.h"        // ft8_tx_get_status (web TX-status banner)
#include "js8_ftx.h"
#include "js8_target.h"           // who the operator is working in JS8
#include "wspr_tx.h"          // the dev "wspr_tx_test" action
#include "ui/wspr_screen_view.h" // wspr_bands - ONE band table for both screens
#include "wspr_selftest.h"    // the dev "wspr_selftest" action
#include "wspr_spots.h"       // GET /api/wspr
#include "wspr_rx.h"         // the RX slot loop
#include "wspr_decode.h"     // the deep-search ration (#367/#376 dev action)
#include "net/wsprnet.h"    // spot publishing (ON by default since 2026-11-19)
#include "ui_mode.h"
#include "ft8_qso.h"          // ft8_qso_get_state / get_target / get_cq_calls_sent
#include "ft8_status.h"       // ft8_status_get
#include "dsp.h"              // dsp_get_peak_dbm_around_vfo
#include "display/display.h"  // display_lock / display_unlock
#include "ui/reader_view.h"   // reader_view_open_help - the /api/cmd "help" action
#include "ui/spot_map_view.h" // the /api/cmd "spotmap" dev action
#include "screenshot/screenshot.h"  // screenshot_capture_rgb565
#include "diag_log.h"         // diag_log_size / diag_log_dl_begin / diag_log_read_from
#include "ui/activation_modal.h" // activation_stop - ONE stop for Tab5 and web
#include "ui/power_cal_modal.h"  // power_cal_list_watts - the SAME calibrated
                                 // ladder the Tab5 slider walks (out_power)
#include "adif/award.h"       // issue 25 roster: DXCC worked/confirmed
#include "adif/subdiv.h"      // issue 25 roster: State code of a decode row
#include "net/state_lookup.h"   // issue 25 roster: HamQTH status
#include "adif/lotw_act.h"    // issue 25 roster slice 2: LoTW users
#include "adif/wavelog_pull.h" // issue 25 roster: confirmations from Wavelog
#include "adif/adif_log.h"    // adif_log_count / adif_log_file_path / adif_log_clear
#include "ft8_hop.h"          // FT8/FT4 band hopping: band names, state
#include "adif/adif_check.h"  // #263 "check my log" - completeness pass
#include "util/dma_owners.h"
#include "util/task_stacks.h"   // on-demand stack headroom (#329)
#include "util/format_freq.h"   // #302 self-test
#include "storage/sd_archive.h"  // sd_archive_is_mounted / sd_archive_log_path / lock / unlock
#include "adif/qrz_upload.h"  // qrz_upload_pending
#include "adif/eqsl_upload.h" // eqsl_upload_pending
#include "adif/cloudlog_upload.h" // cloudlog_upload_pending (#171)
#include "adif/wavelog_radio.h"  // F43
#include "util/net_guard.h"   // net_url_parse - save-time URL sanity only
#include "tx_subnet.h"        // T206 TX interlock - off-subnet requests may not key
#include "feat/voice_tx.h"     // F17b
#include "web_activation.h"
#include "util/ip_guard.h"    // #307: a static IP must not lock the operator out
#include "util/sock_probe.h"  // #313: how many LWIP sockets are left
#include "util/sock_owners.h"  // #313: and WHO is holding them
#include "util/db_gridlines.h" // the dB scale the browser must draw too
#include "adif/lotw_upload.h" // lotw_upload_pending / cert storage
#include "settings.h"          // settings_load_all / settings_set_qrz_api_key
#include "factory_reset.h"     // factory_reset_request (web-triggered NVS reset)
#include "bandplan.h"          // bandplan_get_segments / _effective_region / _seg_color
#include "spots.h"             // spots_get_in_range - live spots for the web spectrum
#include "spot_sig.h"          // spot_sig_for_ref - the ONE rule deciding an ADIF SIG
#include "psk_rx.h"            // propagation feedback - who is hearing US
#include "bt_hid_mouse.h"
#include "hid_cursor.h"
#include "iq_balance.h"        // iq_balance_set_enabled - /api/settings
#include "rx_audio.h"          // live AGC/clip tuning - /api/cmd "rxaudio"
#include "rtty_rx.h"           // /api/cmd "rtty" - R005
#include "rtty_tx.h"           // /api/cmd "rtty_send" / "rtty_stop" - R010, keys the radio
#include "rtty_log.h"          // /api/cmd "rtty_log" / "rtty_contest" - R030
#include "manual_log_modal.h" // manual_log_mode, the Tab5's own rule
#include "feat/psk31_mode.h"  // F06
#include "feat/psk31_tx.h"    // F37: psk31_tx_keyed
#include "feat/olivia_mode.h"
#include "feat/wefax_rx.h" // F08
#include "feat/sstv_tx.h"
#include "web_pic.h"
#include "feat/sstv_mode.h"
#include "feat/sstv_rx.h"
#include "rtty_qso.h"          // /api/cmd "rtty_word" - R030 tap-to-fill
#include "cw_callsign.h"       // cw_call_structure_ok() for rtty_word
#include "ui/rtty_screen_view.h" // /api/cmd "rtty" tune_hz - the Tab5 tap, shared
#include "webradio.h"          // /api/cmd "webradio_play" - a stream without the directory
#include "util/mic_probe.h"    // /api/cmd "mic_probe" - GitHub #17
#include "spur_map.h"          // spur_map_set_enabled - /api/settings
#include "mem_channels.h"      // memory channels - /api/memory
#include "render_waterfall.h"  // live waterfall tuning - /api/settings display group
#include "render.h"            // render_set_waterfall_rows_per_s - same group
#include "ft8_pileup.h"        // pileup list - /api/decodes
#include "ft8_greylist.h"      // grey-list viewer - /api/decodes + greylist_clear
#include "time_sync.h"         // time_sync_get_effective_source - /api/status time_src
#include "ui/date_confirm_modal.h"   // date_check dev action
#include "ui/help_topics.h"    // help_triage_collect / help_topic_get - /api/help
#include "ft8_screen.h"        // decode table + shared ordering - /api/decodes
#include "ft8_robot.h"         // ft8_robot_stand_down - band change stops auto-answer
#include "maidenhead.h"        // km/bearing for /api/decodes, same math as the Tab5
#include "ft8_test.h"          // ft8_op_mode_get / ft8_op_mode_slot_ms
#include <ctype.h>
#include "net/manual_embed.h"  // manual_embed_get - /api/manual serves the built-in manual
#include "config_io.h"         // config_io_export / config_io_import
#include "usb_replug.h"        // usb_replug (hidden /api/cmd recovery action)
#include "gpio_relay.h"        // gpio_pulse - remote relay for a QMX power cycle
#include "unit_gps/unit_gps.h" // /api/status port.gps - the PORT.A pipeline state
#include "util/usb_shutdown.h" // usb_shutdown_graceful - "prepare for flashing"
#include "util/usb_patch_counters.h" // #189: the silent USB patches' fire counts
/* Defined by the lv_event.c guard in managed_components/ (#329,
   tools/patches/apply_lv_event_chain_guard.ps1). Declared here rather than in
   a header because the definition lives in a patched vendor file. */
extern uint32_t qmx_lv_event_chain_bad;
#include "util/dxcc.h"
#include "util/country.h"     // country_display - one country answer for every screen
#include "esp_heap_caps.h"
#include "esp_app_desc.h"
#include "esp_timer.h"         // web tune 60 s safety timeout
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"  // xTaskCreateWithCaps / vTaskDeleteWithCaps
#include "freertos/queue.h"
#include <stdlib.h>
#include <math.h>
#include "esp_attr.h"
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include "tx_band_guard.h"   // T48: refuse to key outside the region's allocation

static const char *TAG = "webserver";

static httpd_handle_t s_server = NULL;

// Background upload task: processes QRZ/eQSL uploads without blocking httpd.
// Runs at priority 3 (below audio/FT8, above idle). Clients poll /api/upload_status
// to check results instead of blocking the request handler.
// UPLOAD_NONE = 0 is the "no upload has run yet" sentinel: s_last_upload is
// zero-initialised, so kind starts here. Real kinds MUST be non-zero - the
// upload_status handler uses "kind != UPLOAD_NONE" to decide whether to emit
// the result fields, and QRZ being 0 previously made a finished QRZ upload
// look like "no result" (browser read uploaded=undefined -> "undefined QSOs").
typedef enum { UPLOAD_NONE = 0, UPLOAD_QRZ, UPLOAD_EQSL, UPLOAD_LOTW, UPLOAD_CLOUDLOG } upload_kind_t;
typedef struct {
    upload_kind_t kind;
} upload_request_t;

static QueueHandle_t s_upload_queue = NULL;
static TaskHandle_t  s_upload_task = NULL;

// Last upload result (protected by static var, single slot - ok for occasional uploads)
static struct {
    upload_kind_t kind;
    int uploaded;
    int failed;
    char error[80];
    // What the SERVER said about a run that SUCCEEDED. LoTW accepts a FILE and
    // processes the QSOs inside it afterwards, so "22 uploaded" is our claim,
    // not theirs - and theirs is the one that answers "why is nothing in my
    // log". Randy N4OPI reported exactly that, and we were discarding the only
    // sentence the server sent us about it.
    char note[120];
    bool busy;
} s_last_upload = {0};
static SemaphoreHandle_t s_upload_mutex = NULL;

// index.html is embedded PRE-GZIPPED, compressed by tools/gzip_asset.py during
// the build - see the block in main/CMakeLists.txt for the measurements.
extern const uint8_t index_html_gz_start[] asm("_binary_index_html_gz_start");
extern const uint8_t index_html_gz_end[]   asm("_binary_index_html_gz_end");

// node-forge (BSD-3-Clause), pre-gzipped, embedded via EMBED_FILES. Served
// with Content-Encoding: gzip for the web UI's browser-side p12 parsing -
// the LoTW cert import. Loaded lazily by the page only when that dialog
// opens, so it costs nothing on a normal page load.
extern const uint8_t forge_js_gz_start[] asm("_binary_forge_min_js_gz_start");
extern const uint8_t forge_js_gz_end[]   asm("_binary_forge_min_js_gz_end");

// The page's identity is the RUNNING FIRMWARE's ELF hash. The page ships inside
// the binary, so it can only change when the firmware does - which makes a
// conditional GET both safe and exact: a reload after a firmware update always
// re-fetches, and a reload of unchanged firmware costs one 304 instead of the
// whole page. Built once, lazily; the hash cannot change while we run.
static const char *page_etag(void)
{
    static char etag[24];
    if (!etag[0]) {
        const esp_app_desc_t *d = esp_app_get_description();
        // 8 bytes of the ELF SHA-256 is ample to tell two builds apart.
        snprintf(etag, sizeof(etag), "\"%02x%02x%02x%02x%02x%02x%02x%02x\"",
                 d->app_elf_sha256[0], d->app_elf_sha256[1],
                 d->app_elf_sha256[2], d->app_elf_sha256[3],
                 d->app_elf_sha256[4], d->app_elf_sha256[5],
                 d->app_elf_sha256[6], d->app_elf_sha256[7]);
    }
    return etag;
}

static esp_err_t root_handler(httpd_req_t *req)
{
    const char *etag = page_etag();

    // Conditional GET first - a matching ETag is a few bytes instead of 83 KB,
    // and on this link that is the difference between a reload being instant
    // and being a six-second wait.
    char inm[32] = {0};
    if (httpd_req_get_hdr_value_str(req, "If-None-Match", inm, sizeof(inm)) == ESP_OK &&
        strcmp(inm, etag) == 0) {
        httpd_resp_set_status(req, "304 Not Modified");
        httpd_resp_set_hdr(req, "ETag", etag);
        return httpd_resp_send(req, NULL, 0);
    }

    const size_t len = (size_t)(index_html_gz_end - index_html_gz_start);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    // Revalidate every time, but revalidation is now cheap (see the ETag above).
    // must-revalidate rather than no-store: a stale page after an update would
    // be far worse than a re-fetch, and the ETag makes that impossible.
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache, must-revalidate");
    httpd_resp_set_hdr(req, "ETag", etag);

    // ⛔ DO NOT PAUSE THE SPECTRUM STREAM HERE. It was added in #229 to give the
    // page the whole uplink, with the reasoning that "the browser fetching the
    // page has no WebSocket open yet". That is true of the browser doing the
    // FETCHING and false of one ALREADY CONNECTED - which is the common case,
    // because the operator has the UI open on another machine while someone
    // else loads it.
    //
    // The cost was not a moment of frozen spectrum. A paused socket sends
    // nothing, so it becomes the least-recently-used socket, and this server
    // runs with lru_purge_enable and max_open_sockets=10 - so a couple of page
    // loads PURGE THE WEBSOCKET. The connected browser gets onclose, shows
    // "reconnecting", waits its 2 s retry and comes back. Reported as a
    // ten-second reconnect within hours of shipping the pause.
    //
    // It is also much less necessary than it was: the page is gzipped now, 263
    // KB -> 83 KB, and ws_push_task backs its own rate off when the link cannot
    // take a frame (#232). Sharing is the right behaviour; starving the live
    // client to serve a new one is not.
    return httpd_resp_send(req, (const char *)index_html_gz_start, len);
}

// FT8/FT4 TX + QSO state for the web page's status banner (Dennis WN4FLA:
// see from another room when the radio stopped calling CQ / timed out and
// needs attention). Mirrors the priority ladder of the Tab5's own left-pane
// label (t_clock_cb in ft8_screen_view.c): ACTIVE > ARMED > DONE > TIMEOUT >
// session-alive > ft8_status passthrough. The clash check is deliberately
// omitted - ft8_tx_is_clashing() walks a heap snapshot of the heard-station
// table and this runs on every 1 Hz status poll.
static void add_ft8_tx_status(cJSON *root)
{
    cJSON *f = cJSON_AddObjectToObject(root, "ft8");
    if (!f) return;

    // Randy N4OPI: the browser needs to SHOW which slot parity a CQ will use,
    // not just set it - a toggle that cannot read the current value is a second
    // source of truth waiting to drift from the Tab5's own button.
    cJSON_AddNumberToObject(f, "cq_parity", ft8_screen_view_get_cq_parity());

    /* FT8/FT4 band hopping - the browser's band line, same source as the
     * Tab5's. Present only while two or more of the radio's bands are ticked. */
    {
        ft8_hop_state_t hs;
        ft8_hop_get_state(&hs);
        if (hs.hopping) {
            cJSON *h = cJSON_AddObjectToObject(f, "hop");
            if (h) {
                cJSON_AddStringToObject(h, "bands", hs.bands);
                if (hs.blocked) cJSON_AddStringToObject(h, "blocked", hs.blocked);
                if (hs.next_band[0]) cJSON_AddStringToObject(h, "next", hs.next_band);
                cJSON_AddNumberToObject(h, "secs", hs.secs_to_hop);
                cJSON_AddBoolToObject(h, "held", hs.held);
                cJSON_AddBoolToObject(h, "next_pending", hs.next_pending);
                /* The CQ split's period, while a CQ run is calling. */
                if (hs.cq_period >= 0 && ft8_qso_get_state() == FT8_QSO_CQ)
                    cJSON_AddStringToObject(h, "cq", hs.cq_period == 0 ? "EVEN" : "ODD");
            }
        }
    }

    /* ⛔ THE SAME WARNING THE TAB5 TOASTS (Randy N4OPI, 2026-10-27). The
     * "no decodes for over N min" notice reached the glass only, so a
     * browser operator watched an empty list with nothing to explain it.
     * Empty while the receiver is decoding, so the page leaves its line
     * alone rather than printing a blank one. */
    cJSON_AddStringToObject(f, "stuck_note", ft8_rx_stuck_note());

    /* ⭐ THE FREE-TEXT RUN, because it is the one transmission that lasts
     * MINUTES rather than one slot. A browser operator who cannot see how far
     * through it is, and cannot tell whether their send was accepted, has no
     * way to decide whether to cancel - and cancelling is the whole reason the
     * progress is worth showing. */
    {
        int sent = 0, total = 0;
        bool run = js8_ftx_active(&sent, &total);
        cJSON_AddBoolToObject(f,   "ftx_active", run);
        cJSON_AddNumberToObject(f, "ftx_sent",   run ? sent + 1 : 0);
        cJSON_AddNumberToObject(f, "ftx_total",  total);
        /* ⭐ THE WORDS GOING OUT, not just "3 of 7" - Ryan KK6DZB after a
         * real QSO. Empty when nothing is being sent, so the page can leave
         * its line alone rather than printing a blank one. */
        char ftxt[80];
        js8_ftx_frame_text(ftxt, sizeof(ftxt));
        cJSON_AddStringToObject(f, "ftx_frame_text", ftxt);
        char res[64];
        ft8_screen_view_freetext_result(res, sizeof(res));
        cJSON_AddStringToObject(f, "ftx_result", res);
    }

    /* ⭐ WHO IS SELECTED IN JS8, AND THE OPENING THAT FOLLOWS FROM IT. A tap
     * on the Tab5 and a click in the browser set the same one piece of state
     * (js8_target.h), so the browser has to be able to READ it or the two
     * surfaces disagree about who is being worked - the same mistake the web
     * Pause button shipped with. js8_prefix is served rather than assembled in
     * JavaScript for the same reason js8_text_plan is: the rule for what a
     * message opens with belongs to the device. */
    {
        char tgt[FT8_CALL_MAX_LEN];
        js8_target_get(tgt, sizeof(tgt));
        cJSON_AddStringToObject(f, "js8_target", tgt);
        char pre[48];
        js8_text_prefix(pre, sizeof(pre));
        cJSON_AddStringToObject(f, "js8_prefix", pre);
        /* The submode, readable for the same reason js8_target is: it is a
         * physical-layer choice set from either surface, and a control that
         * cannot read its own state is a second source of truth. The name is
         * served rather than assembled in JavaScript so both surfaces call the
         * submodes the same thing. */
        cJSON_AddNumberToObject(f, "js8_submode", settings_get_js8_submode());
        cJSON_AddStringToObject(f, "js8_submode_name",
                                ftx_protocol_label(ft8_op_mode_protocol()));
        /* T132: the ALTERNATE submode decoded on a duty cycle as well as the
         * primary, 255 = off. Readable for the same reason the primary is -
         * the drawer and this page both write it, and a control that cannot
         * read its own state is a second source of truth. */
        {
            uint8_t alt = settings_get_js8_alt_submode();
            cJSON_AddNumberToObject(f, "js8_alt_submode", alt);
            cJSON_AddStringToObject(f, "js8_alt_submode_name",
                                    alt == 255 ? "off"
                                    : ftx_protocol_label(js8_alt_proto_for_submode(alt)));
        }
        /* A station that sent the directed command SNR? and has had no answer
         * (Gyula HA3HZ). Served, not inferred from the conversation text: the
         * command is a frame field, and a browser matching on the words would
         * also fire on somebody quoting it in free text. */
        {
            char rq[FT8_CALL_MAX_LEN];
            int  rq_age = 0;
            if (js8_request_get(rq, sizeof(rq), NULL, &rq_age)) {
                cJSON *o = cJSON_AddObjectToObject(f, "js8_snr_req");
                if (o) {
                    cJSON_AddStringToObject(o, "call", rq);
                    cJSON_AddNumberToObject(o, "age_s", rq_age);
                }
            }
        }
    }

    /* ⭐ THE BROWSER MUST BE ABLE TO SEE THE PAUSE, NOT JUST SET IT - the same
     * argument as cq_parity above, and I shipped the web Pause button without
     * it (operator, 2026-09-22: "clicking the web Pause does what it should do
     * if you check the Tab5, but stays the same and still says Pause"). A
     * control that cannot read its own state is a second source of truth. */
    cJSON_AddBoolToObject(f, "pause", ft8_qso_pause_pending());

    /* ⭐ FT8 or FT4, from the engine rather than inferred. The browser used to
     * work this out by looking for "FT4" in the TX status TEXT, which is a
     * guess dressed as a fact: it reads FT8 whenever nothing is transmitting.
     * The mode heading and the preset list both need the real answer, and the
     * device is the only thing that has it. Same rule the FT4 preset list had
     * to learn the hard way this week - one accessor, both screens. */
    cJSON_AddStringToObject(f, "proto",
        ft8_op_mode_name());

    /* ⭐ THE MINI OCCUPANCY STRIP AND THE SLOT CLOCK, so the browser can show
     * what the Tab5's left pane shows. Operator, 2026-09-02: "I want to have
     * the mini E & O strips shown just like on the Tab5 but bigger of course...
     * next to the strips i want to se the 15sec or 7 sec countdown with the
     * pulsing bar - again like the Tab5."
     *
     * Carried on THIS poll rather than by making the page fetch /api/tone as
     * well. It is about 130 bytes, it is only sent while the FT8 screen is up
     * (see the caller), and httpd here is single-worker - a second periodic
     * request is the more expensive of the two by a wide margin.
     *
     * ⚠ The masks are STRINGS, one character per 50 Hz slot. JavaScript cannot
     * hold 52 bits of integer without losing the low ones to the double it
     * would become - the same reason /api/tone sends them this way. */
    {
        int n_slots = 0, n_stations = 0;
        uint64_t mask_e = 0, mask_o = 0;
        ft8_tx_get_tone_occupancy_split(&mask_e, &mask_o, &n_slots, &n_stations);
        char bits[72];
        int n = (n_slots > 0 && n_slots < (int)sizeof(bits)) ? n_slots : 0;
        for (int i = 0; i < n; i++) bits[i] = (mask_e >> i) & 1ULL ? '1' : '0';
        bits[n] = '\0';
        cJSON_AddStringToObject(f, "busy_e", bits);
        for (int i = 0; i < n; i++) bits[i] = (mask_o >> i) & 1ULL ? '1' : '0';
        cJSON_AddStringToObject(f, "busy_o", bits);
        /* Drives the all-grey "nothing heard yet" state - an empty band and a
         * band nobody has listened to must not look alike. */
        cJSON_AddNumberToObject(f, "stations", n_stations);
        cJSON_AddNumberToObject(f, "tone_hz",  ft8_tx_get_tone_pref_hz());
        int partner = 0;
        if (ft8_qso_get_priority_freq(&partner) && partner > 0)
            cJSON_AddNumberToObject(f, "partner_hz", partner);
    }
    {
        /* Slot length and how far into the slot we are. The browser runs the
         * bar off its own clock between polls and re-anchors on each of these,
         * so it stays smooth without a request per frame. */
        const int slot_ms = ft8_op_mode_slot_ms();
        struct timeval tv;
        gettimeofday(&tv, NULL);
        int64_t ms = (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
        cJSON_AddNumberToObject(f, "slot_ms",     slot_ms);
        cJSON_AddNumberToObject(f, "slot_pos_ms", (double)(ms % slot_ms));
        /* Which window this slot is, on the SAME grid the decode list's E/O
         * column uses - so the strip's highlight and the rows agree. */
        cJSON_AddBoolToObject(f, "slot_even", ((ms / slot_ms) % 2) == 0);

        /* Which JS8 pane the screen is showing. Here so a question about the
         * screen can be answered from the API instead of by interrupting the
         * operator - 2026-10-09, chasing an internal-heap regression.
         *
         * ⛔ ALWAYS "all" SINCE T14. The screen stopped having a chosen tab:
         * stations, the conversation and the type box are all up together.
         * The field is kept because it is in the published API and a reader
         * that expects it should see an honest value, not a missing key or a
         * stale "conversation" that was never a reading. */
        cJSON_AddStringToObject(f, "tab", "all");

        /* The newest few conversation entries - what the JS8 screen's
         * Conversation pane is showing.
         *
         * ⛔ IT EXISTS SO THE PANE CAN BE VERIFIED WITHOUT THE OPERATOR'S
         * EYES. The tab name was added for the same reason an hour earlier,
         * and the contents were still invisible: checking whether a decode had
         * reached the screen meant asking him to look, while he was working in
         * the shack.
         *
         * ⚠ EIGHT, not JS8_CHAT_MAX_MSGS. The store holds 32 and each carries
         * up to 240 characters of text, which is about 8 KB of JSON on a
         * response that a browser polls every second. Eight is enough to see
         * that the pane is alive and what is on top of it. */
        if (ft8_op_mode_get() == FT8_OP_MODE_JS8) {
            int n_chat = js8_chat_count();
            if (n_chat > 8) n_chat = 8;
            if (n_chat > 0) {
                cJSON *carr = cJSON_AddArrayToObject(f, "chat");
                for (int i = 0; i < n_chat && carr; i++) {
                    js8_chat_msg_t cm;
                    if (!js8_chat_at(i, &cm)) continue;
                    cJSON *o = cJSON_CreateObject();
                    cJSON_AddStringToObject(o, "kind",
                                            cm.kind == JS8_CHAT_FREETEXT ? "freetext"
                                                                         : "directed");
                    cJSON_AddStringToObject(o, "sender", cm.sender);
                    cJSON_AddStringToObject(o, "text",   cm.text);
                    cJSON_AddNumberToObject(o, "hz",     cm.freq_hz);
                    /* ⛔ THE BAND THE CONVERSATION RAN ON. "hz" above is the
                     * AUDIO OFFSET, so the client cannot work the band out
                     * from this response, and /api/log DRAINS on read - it
                     * cannot be reconstructed later either. It has to be in
                     * the JSON. Emitted even when empty, so a client can tell
                     * "not known" from "field missing in an old build". */
                    cJSON_AddStringToObject(o, "band",   cm.band);
                    cJSON_AddNumberToObject(o, "dial_hz", cm.dial_hz);
                    cJSON_AddNumberToObject(o, "utc",    (double)cm.first_utc);
                    cJSON_AddNumberToObject(o, "frames", cm.frames);
                    cJSON_AddBoolToObject(o,   "active", cm.active);
                    cJSON_AddBoolToObject(o,   "truncated", cm.truncated);
                    /* ⛔ WHICH SPEED HEARD IT (T132). With the duty-cycled
                     * alternate decode on, a row no longer implies the
                     * primary submode, and a station heard on an alternate
                     * CANNOT be worked from here - our TX is on the primary.
                     * Emitted always, so a client can tell "not known" from
                     * "field missing in an old build". */
                    cJSON_AddStringToObject(o, "submode",
                                            ftx_protocol_label((ftx_protocol_t)cm.proto));
                    cJSON_AddItemToArray(carr, o);
                }
            }
        }

        /* JS8 free text in flight (J7). Omitted entirely when nothing is in
         * flight, so a client cannot mistake an empty array for a decoder
         * that broke. ⚠ "text" can be empty while "frames" is not - see
         * ft8_js8_freetext_t. */
        int n_ft = ft8_js8_freetext_count();
        if (n_ft > 0) {
            cJSON *arr = cJSON_AddArrayToObject(f, "freetext");
            for (int i = 0; i < n_ft && arr; i++) {
                ft8_js8_freetext_t ft;
                if (!ft8_js8_freetext_at(i, &ft)) continue;
                cJSON *o = cJSON_CreateObject();
                cJSON_AddStringToObject(o, "sender", ft.sender);
                cJSON_AddStringToObject(o, "text",   ft.text);
                cJSON_AddNumberToObject(o, "hz",     ft.freq_hz);
                cJSON_AddNumberToObject(o, "frames", ft.frames);
                cJSON_AddNumberToObject(o, "secs",   ft.secs);
                cJSON_AddBoolToObject(o, "compressed", ft.compressed);
                cJSON_AddBoolToObject(o, "truncated",  ft.truncated);
                cJSON_AddItemToArray(arr, o);
            }
        }
    }

    char tx_text[32];
    int  secs_until = 0;
    ft8_tx_state_t  tx_st  = ft8_tx_get_status(tx_text, sizeof(tx_text), &secs_until);
    ft8_qso_state_t qso_st = ft8_qso_get_state();

    // CQ auto-stop progress, same wording as the Tab5 label.
    char cq_line[32] = "";
    int  cq_sent = ft8_qso_get_cq_calls_sent();
    if (cq_sent >= 0 && tx_st != FT8_TX_IDLE) {
        SETTINGS_ON_HEAP(cfg);
        settings_load_all(cfg);
        if (cfg->cq_max_calls > 0)
            snprintf(cq_line, sizeof(cq_line), " - call %d of %d", cq_sent + 1, cfg->cq_max_calls);
        else
            snprintf(cq_line, sizeof(cq_line), " - call %d", cq_sent + 1);
    }

    const char *st;
    char b[160];
    // SWR protection latched, above everything else - the transmitter is
    // refusing to key until cleared, same rule and same wording as the
    // Tab5's own left-pane label (t_clock_cb, ft8_screen_view.c). Before
    // this the web UI had NO visibility at all: the abort behind a trip
    // reads through ft8_status_get() as a bare "QSO Cancelled", with no way
    // to tell a fault from an ordinary cancel, and no way to clear it short
    // of walking over to the Tab5 (Randy N4OPI).
    float trip_swr = 0.0f;
    if (ft8_tx_swr_tripped(&trip_swr)) {
        st = "swr_fault";
        snprintf(b, sizeof(b), "SWR %.1f:1 - TX STOPPED - check antenna - tap to clear",
                 (double)trip_swr);
    } else if (tx_st == FT8_TX_ACTIVE) {
        st = "active";
        // Shorter on purpose (operator, 2026-09-05) - one less word to fit
        // before this line's own ellipsis truncation has to start eating
        // the callsign.
        snprintf(b, sizeof(b), "TX'ing: %s%s", tx_text, cq_line);
    } else if (tx_st == FT8_TX_ARMED) {
        st = "armed";
        // The countdown used to be baked into this string ("... (~Ns)") -
        // the one piece of it an operator actually needs a fresh reading of
        // every second - and a long callsign/cq_line combination could push
        // it past the box's single-line width, ellipsis-truncating exactly
        // the seconds figure (Randy N4OPI: "in the boxes is a figure (~1...
        // that is cut off - what is it?"). It is now its own field
        // (armed_secs, below) rendered as a small badge that can never be
        // truncated away, so it is left out of the truncatable text here.
        snprintf(b, sizeof(b), "TX armed: %s%s", tx_text, cq_line);
    } else if (qso_st == FT8_QSO_DONE) {
        st = "done";
        char target[FT8_CALL_MAX_LEN];
        ft8_qso_get_target(target, sizeof(target));
        // Held for their report (ft8_rcvd_hold.h) is not "complete".
        if (ft8_qso_done_log_held())
            snprintf(b, sizeof(b), "QSO %s: done - no report yet, log held", target);
        else
            snprintf(b, sizeof(b), "QSO %s: complete!", target);
    } else if (qso_st == FT8_QSO_TIMEOUT) {
        st = "timeout";
        char target[FT8_CALL_MAX_LEN];
        ft8_qso_get_target(target, sizeof(target));
        snprintf(b, sizeof(b), "QSO %s: timeout", target);
    } else if (qso_st == FT8_QSO_CQ || qso_st == FT8_QSO_WAIT_RPT ||
               qso_st == FT8_QSO_WAIT_ROGER || qso_st == FT8_QSO_WAIT_RR73) {
        // Session alive, nothing armed (busy-station hold, CQ auto-stop's
        // final listening slot, or a transient between re-arms).
        st = "wait";
        char status[96];
        ft8_status_get(status, sizeof(status));
        snprintf(b, sizeof(b), "%s", status[0] ? status : "QSO waiting");
    } else {
        // Idle passthrough - this is where "CQ stopped after N calls - no
        // answer" (the auto-stop's persistent message) shows up.
        st = "idle";
        char status[96];
        ft8_status_get(status, sizeof(status));
        snprintf(b, sizeof(b), "%s", status[0] ? status : "Idle");
    }
    cJSON_AddStringToObject(f, "st",   st);
    cJSON_AddStringToObject(f, "text", b);
    /* The finished contact that has not been acknowledged yet (Don WB0LQW).
     * A FIELD, not a new `st` value: the contact genuinely is done and logged,
     * and re-labelling the state would have changed what every other reader of
     * `st` believes - the TX pill, the slot-row highlight and the override row
     * all switch on it. This only says "there is still something to re-send",
     * which is exactly what the override row needs to stay up for. */
    {
        char fw_call[FT8_CALL_MAX_LEN] = {0};
        int  fw_sent = 0, fw_max = 0;
        if (ft8_qso_final_watch(fw_call, sizeof(fw_call), &fw_sent, &fw_max)) {
            cJSON *fw = cJSON_AddObjectToObject(f, "final_watch");
            if (fw) {
                char fw_extra[16] = {0};
                ft8_qso_final_extra(fw_extra, sizeof(fw_extra));
                cJSON_AddStringToObject(fw, "call",  fw_call);
                cJSON_AddStringToObject(fw, "extra", fw_extra);
                cJSON_AddNumberToObject(fw, "sent",  fw_sent);
                cJSON_AddNumberToObject(fw, "max",   fw_max);
            }
        }
    }
    if (tx_st == FT8_TX_ARMED) cJSON_AddNumberToObject(f, "armed_secs", secs_until);
    /* Pending automatic re-calls (issue #27): the radio can key for these
     * with no tap from anyone, so the page must be able to show them. */
    {
        ft8_qso_recall_t rc[4];
        int nrc = ft8_qso_recall_list(rc, 4);
        if (nrc > 0) {
            cJSON *arr = cJSON_AddArrayToObject(f, "recall");
            for (int i = 0; arr && i < nrc; i++) {
                cJSON *o = cJSON_CreateObject();
                if (!o) break;
                cJSON_AddStringToObject(o, "call", rc[i].call);
                cJSON_AddNumberToObject(o, "secs", rc[i].secs_left);
                cJSON_AddItemToArray(arr, o);
            }
        }
    }

    // Power and SWR from the last burst (Randy N4OPI, top of his list for
    // operating FT8 from another room: "Ability to see Power out and SWR. As it
    // is I have no idea if I'm even transmitting."). The Tab5 already shows
    // this; the browser had no way to tell a working transmitter from a silent
    // one. age_s lets the page say "last TX 40 s ago" rather than implying the
    // reading is live - the values come from the PC;/SW; query at the END of a
    // burst, not continuously.
    {
        float pw = -1.0f, sw = -1.0f;
        float age_s = ft8_tx_get_last_power_swr(&pw, &sw);
        if (age_s >= 0.0f) {
            cJSON_AddNumberToObject(f, "tx_age_s", (double)age_s);
            if (pw >= 0.0f) cJSON_AddNumberToObject(f, "tx_w",   (double)pw);
            if (sw >= 0.0f) cJSON_AddNumberToObject(f, "tx_swr", (double)sw);
        }
    }
    // Outcome of the last browser-initiated reply ("Armed: ...", "Busy: ...",
    // "X is no longer in the decode list"). Sticky until the next request.
    const char *wr = ft8_screen_view_get_web_reply_result();
    if (wr && wr[0]) cJSON_AddStringToObject(f, "web_r", wr);
}

// --- Web Antenna Tune (QMX 1.04+) -------------------------------------------
//
// Tune KEYS THE RADIO CONTINUOUSLY, so this session carries the same safety
// rails as the Tab5's tune_modal.c, independently:
//   * hard 60 s timeout (esp_timer) that restores the prior mode - a dropped
//     browser tab must never leave a carrier on the air
//   * the prior mode is restored on stop, never a bare MD0; (the CAT manual's
//     Set list has no 0 - see docs/qmx-1_04-cat-comparison.md)
//   * NO radio-side exit detection, because none is possible: after MD8; the
//     QMX answers MD; with the PRE-Tune mode digit, not 8 (CLAUDE.md, "MD;
//     reports the PRE-Tune mode while the radio is tuning"). This code used to
//     read ui_get_mode_str() every status poll and stand the session down when
//     it wasn't "TUNE" - which was true from the FIRST poll, so every web tune
//     silently cancelled itself ~1 s in: it stopped the 60 s safety timer and
//     the SWR poll WITHOUT restoring the mode, leaving the radio keyed with no
//     automatic recovery, and made tune_stop a no-op (web_tune_stop returns
//     early on !s_web_tune_active). Fixed 2026-08-09. tune_modal.c had already
//     learned this on 2026-07-03; this file re-made the mistake independently.
//     The 60 s timeout is the only automatic exit, exactly as on the Tab5.
// Gated on cat_qmx_fw_at_least(1,4,0) like the Tab5 button. If the Tab5's own
// tune modal is in use at the same moment the two would fight over the mode -
// single-operator device, judged acceptable, same as two fingers on one radio.
// ONE definition of the safety limit. It used to be an inline 60 * 1000000LL at
// the esp_timer_start_once() below, and /api/status now reports the time left -
// two numbers that must agree, so there is only one of them.
#define WEB_TUNE_LIMIT_US (60 * 1000000LL)

/* The TX interlock pre-flight for an /api/cmd action that can transmit (T206).
 * tx_subnet.h holds the whole argument; this is only the HTTP half of it.
 *
 * Returns true to carry on. On a refusal it has ALREADY answered the request
 * with 403 and the reason in words, and deleted `root` - because a refusal
 * that reaches only the device log is invisible to the browser that was
 * refused. That is T94 exactly: the terminal door's refusals went into a field
 * nothing off the relevant screen could read, so the operator saw a silent
 * nothing. `tx_interlock` is in the body as well so a page can tell this
 * refusal from the band guard's without parsing English.
 *
 * NOT applied to the actions that STOP something - tune_stop, rtty_stop,
 * cw_cancel, js8_text_cancel, and qso_override's cancel/pause/skip. Refusing a
 * stop would be the interlock holding a transmitter on the air, and nothing is
 * worth that; "never leave the radio transmitting" outranks who is asking. */
static bool tx_subnet_cmd_ok(httpd_req_t *req, cJSON *root, const char *what)
{
    char serr[220];
    if (tx_subnet_allows_req(req, what, serr, sizeof serr)) return true;
    if (root) cJSON_Delete(root);
    cJSON *rj = cJSON_CreateObject();
    if (rj) {
        cJSON_AddBoolToObject(rj, "ok", false);
        cJSON_AddStringToObject(rj, "error", serr);
        cJSON_AddBoolToObject(rj, "tx_interlock", true);
    }
    char *rs = rj ? cJSON_PrintUnformatted(rj) : NULL;
    if (rj) cJSON_Delete(rj);
    httpd_resp_set_status(req, "403 Forbidden");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, rs ? rs :
        "{\"ok\":false,\"tx_interlock\":true,"
        "\"error\":\"refused: this request is not on the Tab5's own network\"}");
    if (rs) free(rs);
    return false;
}

static volatile bool s_web_tune_active = false;
static char          s_web_tune_prior[8] = "USB";
static esp_timer_handle_t s_web_tune_timer = NULL;
static volatile int64_t s_web_tune_started_us = 0;

static void web_tune_stop(bool restore)
{
    if (!s_web_tune_active) return;
    s_web_tune_active = false;
    if (s_web_tune_timer) esp_timer_stop(s_web_tune_timer);
    cat_tune_poll_set_active(false);
    if (restore) cat_request_mode(s_web_tune_prior);
    // The label has to be put back explicitly: the MD; poll only calls
    // ui_update_mode() when the DIGIT changes, and the digit never changed
    // (it read the pre-Tune mode the whole time), so nothing else will ever
    // clear the "TUNE" we set on start.
    ui_update_mode(s_web_tune_prior);
    ESP_LOGW(TAG, "web tune: stopped (%s)", restore ? "mode restored" : "radio already out");
}

static void web_tune_timeout_cb(void *arg)
{
    (void)arg;
    ESP_LOGW(TAG, "web tune: 60 s safety timeout");
    web_tune_stop(true);
}

/* `req` is the request that asked for the tune, for the TX interlock (T206):
 * the check belongs AT the keying site, the same shape as the band guard call
 * below, not only in the dispatcher that called this. `tune_err` carries the
 * refusal back so the browser is told, not just the log. */
static bool web_tune_start(httpd_req_t *req, char *tune_err, size_t tune_err_len)
{
    if (tune_err && tune_err_len) tune_err[0] = 0;
    if (!cat_qmx_fw_at_least(1, 4, 0)) return false;
    if (s_web_tune_active) return true;               // idempotent
    // Never over an FT8 burst - the poll pause and the mode write would fight.
    if (ft8_tx_get_status(NULL, 0, NULL) == FT8_TX_ACTIVE) return false;
    // Never while the operator has released the radio: Tune keys a carrier, and
    // the mode write it needs would go into a menu they are standing in front of.
    if (cat_user_pause_active()) return false;
    /* ⛔ BAND GUARD (T48), and the browser path needs it at least as much as
     * the Tab5's: nobody is standing in front of the radio. Tune keys a
     * carrier on the DIAL in MD8 - no audio offset. */
    /* T206 TX INTERLOCK. Tune keys a carrier for up to a minute with nobody in
     * the room; if the request did not come from this network it does not get
     * to do that. Read from the SOCKET, never from a header - see tx_subnet.h. */
    {
        char serr[220];
        if (!tx_subnet_allows_req(req, "Antenna Tune", serr, sizeof serr)) {
            if (tune_err && tune_err_len) snprintf(tune_err, tune_err_len, "%s", serr);
            return false;
        }
    }
    {
        char gerr[160];
        uint32_t d = cat_get_frequency();
        if (!tx_band_guard_allows(d, d, "Antenna Tune", gerr, sizeof gerr)) {
            ui_toast_alert_ms(gerr, 15000);
            ESP_LOGE(TAG, "web tune REFUSED: %s", gerr);
            return false;
        }
    }
    const char *cur = cat_get_mode_str();
    snprintf(s_web_tune_prior, sizeof(s_web_tune_prior), "%s",
             (cur && cur[0] && strcmp(cur, "TUNE") != 0) ? cur : "USB");
    if (!s_web_tune_timer) {
        const esp_timer_create_args_t a = { .callback = web_tune_timeout_cb, .name = "web_tune" };
        if (esp_timer_create(&a, &s_web_tune_timer) != ESP_OK) return false;
    }
    s_web_tune_active = true;
    s_web_tune_started_us = esp_timer_get_time();
    cat_request_mode("TUNE");
    cat_tune_poll_set_active(true);
    esp_timer_start_once(s_web_tune_timer, WEB_TUNE_LIMIT_US);
    // Say so on the Tab5 as well (TODO #95d). A tune started from a browser
    // keys the radio for up to a minute while anyone standing at the Tab5 sees
    // nothing at all - the top bar keeps showing the pre-Tune mode, because
    // MD; reports that throughout (see CLAUDE.md). Someone in the room has to
    // be able to tell the transmitter is on and that it was not them.
    ui_update_mode("TUNE");
    ui_toast(LV_SYMBOL_WARNING " Antenna Tune started from the web UI");
    ESP_LOGW(TAG, "web tune: STARTED (prior mode %s, 60 s limit)", s_web_tune_prior);
    return true;
}

static esp_err_t status_handler(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);

    cJSON *batt = cJSON_AddObjectToObject(root, "battery");
    /* status_battery_display_level(), not battery_get_level(): the browser must
     * show the same number as the Tab5 bar, including the charge-limit cap.
     * Two screens reading one quantity differently is the exact fault reported
     * for DT and for the S-meter earlier on 2026-10-09. */
    cJSON_AddNumberToObject(batt, "level",    status_battery_display_level());
    cJSON_AddNumberToObject(batt, "mv",       battery_get_mv());
    cJSON_AddBoolToObject  (batt, "charging", battery_is_charging());
    // The Tab5's own bottom bar has honoured battery_present() since the
    // no-battery detector was added, but this endpoint never sent it - so the
    // browser had no way to tell a real reading from the erratic rail of a unit
    // with no pack fitted, and showed a percentage either way (#194).
    cJSON_AddBoolToObject  (batt, "present",  battery_present());
    // Same reasoning as the Tab5's own "(limit)" suffix (Don N2VGU): without
    // this, "not charging" reads identically whether it's capped on purpose
    // or something is actually wrong - and that's at least as useful to know
    // checking from another room as it is looking at the Tab5 itself.
    cJSON_AddBoolToObject  (batt, "limit",    status_charge_limit_active());

    cJSON *wifi_obj = cJSON_AddObjectToObject(root, "wifi");
    cJSON_AddStringToObject(wifi_obj, "ssid", wifi_get_ssid());
    cJSON_AddNumberToObject(wifi_obj, "rssi", wifi_get_rssi_dbm());
    cJSON_AddStringToObject(wifi_obj, "ip",   wifi_get_ip());
    // The setter (wifi_prefer) must be readable back, or it is a second
    // source of truth waiting to drift - the same argument as ft8.pause
    // above. Empty string = no preference set.
    {
        char pref[33];
        settings_get_wifi_preferred_ssid(pref);
        cJSON_AddStringToObject(wifi_obj, "preferred_ssid", pref);
    }

    cJSON_AddNumberToObject(root, "freq_hz",     (double)cat_get_frequency());
    /* RTTY page: Freq shows dial + this (the MARK) - rtty_screen_view.h. */
    if (ui_mode_get() == UI_MODE_RTTY)
        cJSON_AddNumberToObject(root, "rtty_mark_off", rtty_screen_view_mark_offset_hz());
    cJSON_AddStringToObject(root, "qmx_fw",       cat_get_qmx_fw());
    cJSON_AddStringToObject(root, "mode",         ui_get_mode_str());
    // Decoded CW, EXACTLY the line the Tab5 is drawing - same grid, same wrap
    // position, same two-column gap - because the operator asked for the two
    // screens to be identical and rendering it twice from the raw text would
    // drift the moment either side changed. Only in CW/CW-R, and only when the
    // operator has it switched on, so it costs nothing the rest of the time.
    {
        const char *m = cat_get_mode_str();
        bool cw = m && (strcmp(m, "CW") == 0 || strcmp(m, "CW-R") == 0);
        if (cw && settings_get_cw_decode_en()) {
            /* CW_GRID_CELLS, not CW_LINE_COLS - the grid is CW_LINE_ROWS rows
             * and cw_decode_line() fills whatever it is given, so a one-row
             * buffer silently truncated the second line away and the browser
             * drew an empty lower row while the Tab5 drew both. Caught on the
             * bench the same evening the two-line pane shipped. */
            char line[CW_GRID_CELLS + 1];
            cw_decode_line(line, sizeof(line));
            cJSON *c = cJSON_CreateObject();
            if (c) {
                cJSON_AddStringToObject(c, "line", line);
                /* The write position, so the browser can colour the two passes
                 * the way the Tab5 does. Sent rather than re-derived - the
                 * whole reason cw_decode.c owns the one line model is that two
                 * copies of "where does the next character go" drift. */
                cJSON_AddNumberToObject(c, "col", cw_decode_line_col());
                cJSON_AddNumberToObject(c, "wpm", cw_decode_wpm());
                /* ⭐ WHICH CELLS WERE OUR OWN KEYING (Sam W7STF, T06). Sent as
                 * a '0'/'1' string the same length as "line", so the browser
                 * can colour it per cell without knowing anything about TB's
                 * t-field - same reason "col" is sent rather than re-derived.
                 * A string, not a bitmask: it costs a few hundred bytes on a
                 * poll that already carries the line itself, and a mask would
                 * need endianness and bit order agreeing in two places. */
                uint8_t txm[CW_GRID_CELLS];
                size_t  txn = cw_decode_line_tx(txm, sizeof(txm));
                char    txs[CW_GRID_CELLS + 1];
                for (size_t i = 0; i < txn; i++) txs[i] = txm[i] ? '1' : '0';
                txs[txn] = '\0';
                cJSON_AddStringToObject(c, "tx", txs);
                /* ⭐ THE GRID SHAPE, SENT. The browser had COLS = 72 and two
                 * hardcoded row elements, so CW_LINE_ROWS 2 -> 4 would have
                 * left it drawing half the line with no error anywhere - the
                 * same silent truncation the comment above records from the
                 * evening the two-line pane shipped, in the other direction.
                 * One definition, and the page draws what it is told. */
                /* ⚠ cw_decode_rows(), NOT CW_LINE_ROWS. Since 2026-10-17 the
                 * constant is only the maximum and the count in use is a
                 * setting (Bryan N0LUF). Sending the constant would have the
                 * page draw four rows while the decoder wrapped over two -
                 * two of them permanently blank. */
                cJSON_AddNumberToObject(c, "rows", cw_decode_rows());
                cJSON_AddNumberToObject(c, "cols", cw_decode_cols());
                cJSON_AddItemToObject(root, "cw", c);
            }
        }
    }

    /* T159 (Ralph DL1HR): the CW page itself, for remote operation - distinct
     * from the "cw" decode object above, which is gated on the RADIO's mode
     * and sent regardless of which Tab5 screen is up. This one is gated on
     * the Tab5 screen, because macros and a send box only mean anything there.
     * Macro TEXT is sent raw, placeholders and all ({MYCALL} etc.) - the
     * browser shows exactly what the Tab5's own un-expanded button face would,
     * and cw_screen_view.c expands it at send time either way. Editing the six
     * macros remains Tab5-only for now; see T159's TODO row. */
    if (ui_mode_get() == UI_MODE_CW) {
        SETTINGS_ON_HEAP(cws);
        settings_load_all(cws);
        cJSON *ctx = cJSON_AddObjectToObject(root, "cw_tx");
        if (ctx) {
            cJSON *macros = cJSON_AddArrayToObject(ctx, "macros");
            for (int i = 0; i < 6; i++)
                cJSON_AddItemToArray(macros, cJSON_CreateString(
                    cws->cw_msg_set ? cws->cw_msg_b[i] : cws->cw_msg[i]));
            cJSON_AddBoolToObject(ctx, "set_b", cws->cw_msg_set != 0);
            cJSON_AddStringToObject(ctx, "last_sent", cw_screen_view_last_sent());
            cJSON_AddStringToObject(ctx, "contest_name", cws->cw_contest_name);
            // Type-ahead: typed but not yet handed to the radio, and the TB
            // t-field (0-9, 9 = "9 or more", -1 unknown) for what it holds.
            cJSON_AddNumberToObject(ctx, "queued", cw_screen_view_queued());
            cJSON_AddNumberToObject(ctx, "keying", cat_get_cw_tx_remaining());
            /* The station card, for the browser (Gyula HA3HZ, 2026-11-10: on a
             * weak signal nothing decodes, and the page had nowhere to type
             * the other station's callsign - {CALL} could only be set on the
             * Tab5). "target" is the adopted station, "heard" the last call
             * the decoder caught, "rst_rcvd" what was copied from the target.
             * peek, not get: the get consumes the LVGL tick's auto-adopt. */
            {
                char tgt[20] = "", hrd[20] = "", rst[8] = "";
                int age = 0;
                cw_qso_get_target(tgt, sizeof(tgt));
                bool have = cw_qso_peek_heard(hrd, sizeof(hrd), &age);
                cw_qso_get_rst_rcvd(rst, sizeof(rst));
                cJSON_AddStringToObject(ctx, "target", tgt);
                cJSON_AddStringToObject(ctx, "heard", have ? hrd : "");
                cJSON_AddNumberToObject(ctx, "heard_age_s", have ? age : -1);
                cJSON_AddStringToObject(ctx, "rst_rcvd", rst);
            }
        }
    }

    /* @ST THE TWO FIELDS THE NEW TOP-BAR CONTROLS RUN ON (Ralph DL1HR).
     *
     * keyer_wpm is the CACHED read-back, and the cache is the whole point:
     * @NO DO NOT CALL cat_query_keyer_wpm() HERE. This handler runs on every
     * status poll, and hanging the query off a per-poll path is exactly the
     * mistake made when the keyer control was first built - a KS query every
     * 200 ms, for ever. The value is refreshed on the CAT link-up edge and
     * again after every write, which is all a 1 Hz pill needs.
     *
     * -1 until the radio has ever answered; the page shows "--" for that and
     * must not render it as a speed.
     *
     * rit_parked_hz is 0 unless an offset is standing by, and it is what lets
     * the web say "Restore +120" rather than offering a button whose effect
     * the operator has to remember. */
    cJSON_AddNumberToObject(root, "keyer_wpm",    cat_get_keyer_wpm());
    cJSON_AddNumberToObject(root, "rit_parked_hz", ui_rit_parked_hz());
    cJSON_AddStringToObject(root, "band",         ui_get_band_label_str());
    /* Three pages now. Asked of ui_mode rather than of the FT8 view, so a new
     * page cannot be reported as "panadapter" just because FT8 is not up. */
    cJSON_AddStringToObject(root, "screen",
        ui_mode_get() == UI_MODE_FT8  ? "ft8"  :
        ui_mode_get() == UI_MODE_WSPR ? "wspr" :
        ui_mode_get() == UI_MODE_CW   ? "cw"   :
        ui_mode_get() == UI_MODE_RTTY ? "rtty" : "panadapter");
    /* F09-F11: which of the keyboard-mode page's variants is up, and which of
     * the picture pages the drawer offers. */
    {
        const rtty_variant_t v = rtty_variant();
        cJSON_AddStringToObject(root, "rtty_var", v == RTTY_VAR_SSTV ? "sstv" :
                                v == RTTY_VAR_WEFAX ? "wefax" : v == RTTY_VAR_NAVTEX ? "navtex" :
                                v == RTTY_VAR_PSK31 ? "psk31" : v == RTTY_VAR_OLIVIA ? "olivia" : "");
        cJSON_AddBoolToObject(root, "psk31_on", psk31_mode_enabled());
        cJSON_AddBoolToObject(root, "olivia_on", olivia_mode_enabled());
        cJSON_AddBoolToObject(root, "sstv_on", sstv_mode_enabled());
        cJSON_AddBoolToObject(root, "wefax_on", wefax_mode_enabled());
        cJSON_AddBoolToObject(root, "navtex_on", navtex_mode_enabled());
    }
    /* ⚠ ALSO IN /api/settings, AND BOTH ARE NEEDED. The web UI shows or hides
     * the whole WSPR card from THIS field, on the 1 Hz status poll - it never
     * reads /api/settings. Adding it only there (which is what shipped first)
     * left the card permanently hidden even with the feature enabled, and no
     * host test could see it: the bug is which endpoint serves the field, not
     * what the field contains. */
    cJSON_AddBoolToObject(root, "wspr_en", wspr_feature_enabled());
    /* So the browser can grey its own "Switch to CW" rather than offering a
     * door that answers 403 - the refusal below is the authority, this is
     * only the menu agreeing with it in advance. */
    cJSON_AddBoolToObject(root, "cw_en", settings_get_cw_page_en());
    // #218: firmware version + whether a newer release exists. The update check
    // has run since v1.1 but announced itself ONLY inside the on-device Reader,
    // so anyone who never opened the manual was never told - which is how people
    // end up several releases behind. The browser is where most users actually
    // look, so it says so here too.
    {
        cJSON *up = cJSON_AddObjectToObject(root, "update");
        cJSON_AddStringToObject(up, "running", esp_app_get_description()->version);
        // A real per-build signature, found needed 2026-09-04: "running" is
        // git-describe-based and stays "v1.10.8-dirty" for EVERY WIP build in
        // an uncommitted worktree, so the operator had no way to confirm a
        // specific flash actually landed without asking me to read the
        // serial log for them. built_at is the COMPILE timestamp - ESP-IDF
        // stamps this automatically into esp_app_desc_t, changes on every
        // single rebuild with zero extra bookkeeping, and is checkable
        // straight from the browser.
        {
            char built_at[40];
            snprintf(built_at, sizeof(built_at), "%s %s",
                     esp_app_get_description()->date, esp_app_get_description()->time);
            cJSON_AddStringToObject(up, "built_at", built_at);
        }
        char latest[32] = "";
        update_check_get_latest(latest, sizeof(latest));
        cJSON_AddStringToObject(up, "latest",    latest);
        cJSON_AddBoolToObject(up,   "available", update_check_available());
        // Both screens must be able to say "asking" rather than repeat the
        // previous verdict while a check is in flight - see
        // update_check_in_progress().
        cJSON_AddBoolToObject(up,   "checking",  update_check_in_progress());
        int opct = 0; char omsg[128];
        ota_state_t ost = ota_update_get_state(&opct, omsg, sizeof(omsg));
        const char *ostr = (ost == OTA_RUNNING) ? "running"
                         : (ost == OTA_DONE)    ? "done"
                         : (ost == OTA_FAILED)  ? "failed" : "idle";
        cJSON_AddStringToObject(up, "ota",       ostr);
        cJSON_AddNumberToObject(up, "ota_pct",   opct);
        char over[32];
        ota_update_get_target_version(over, sizeof(over));
        if (over[0]) cJSON_AddStringToObject(up, "ota_ver", over);
        if (omsg[0]) cJSON_AddStringToObject(up, "ota_error", omsg);
    }
    // #217: WS health, so a reported PSD stall can be matched against what the
    // device actually did. Sam W7STF sees occasional 3-6 s stalls and says it
    // may be his PC - these numbers are how anyone can tell. `partial` is the
    // #193 corruption being healed rather than shipped; `closes`/`takeovers`
    // moving during a stall means the device dropped the session.
    {
        uint32_t ws_sess = 0, ws_take = 0, ws_close = 0, ws_part = 0;
        webserver_ws_stats(&ws_sess, &ws_take, &ws_close, &ws_part);
        cJSON *ws = cJSON_AddObjectToObject(root, "ws");
        cJSON_AddNumberToObject(ws, "sessions",  ws_sess);
        cJSON_AddNumberToObject(ws, "takeovers", ws_take);
        cJSON_AddNumberToObject(ws, "closes",    ws_close);
        cJSON_AddNumberToObject(ws, "partial",   ws_part);
    }
    /* The waterfall rate, so the BROWSER can honour 0 = off.
     * It lives here rather than in a cached copy of /api/settings
     * because the page already polls this once a second, which means
     * there is one source of truth and no stale client-side value if
     * the setting is changed from the Tab5 drawer instead. */
    cJSON_AddNumberToObject(root, "wf_rows_per_s",
                            (double)settings_get_wf_rows_per_s());
    /* The peak-hold window, here for exactly the reason above: the BROWSER
     * runs its own copy of the hold, and a value cached from /api/settings
     * would go stale the moment the setting is changed on the Tab5. */
    cJSON_AddNumberToObject(root, "peak_hold_s",
                            (double)settings_get_spec_peak_s());
    cJSON_AddBoolToObject(root, "server_mode", ui_get_server_mode());
    // TX/QSO banner data, only while the FT8/FT4 screen is live (the FT8
    // engine doesn't run otherwise, so its status would be stale text).
    if (ft8_screen_view_is_active())
        add_ft8_tx_status(root);
    {
        uint32_t bw = ui_get_passband_width_hz();
        if (bw == 0) {
            /* Mode defaults, for the width READOUT only, before CAT has
             * answered FW;. This block used to carry the comment "matches Tab5
             * compute_passband_edges_hz" - i.e. it admitted to being a copy of a
             * rule that lives elsewhere, and there were then THREE
             * implementations of the passband: this one, the real one in ui.c,
             * and a fourth-hand version in the browser. The EDGES below are now
             * asked for rather than re-derived, so this survives only to put a
             * plausible number next to "BW" on a radio that has not spoken yet. */
            const char *m = ui_get_mode_str();
            if      (strstr(m, "CW"))   bw = 300;
            else if (strstr(m, "AM"))   bw = 6000;
            else if (strstr(m, "FM"))   bw = 10000;
            else                        bw = 2700;  // USB/LSB/DiGi
        }
        /* ⛔ IN AM THE RADIO'S FIGURE IS NOT OUR FILTER. The QMX has no
         * selectable AM bandwidth - FW; is GET-only and answers 3200 for
         * everything but CW - and Q9 hands us RAW I/Q, so the width that
         * actually shapes the audio is the Tab5's own AM demod filter.
         * The page read "BW 3200 Hz" in AM and could not change it: the
         * same complaint Bryan N0LUF made about the glass before ui.c's
         * AM branch landed - correct for the radio, useless to him.
         *
         * RF width, so twice the half-bandwidth the demodulator works
         * in - the convention ui.c's am_bw[] list uses, and the one
         * every amateur AM figure is quoted in. */
        if (strstr(ui_get_mode_str(), "AM")) {
            bw = (uint32_t)(rx_audio_get_am_half_bw_hz() * 2);
        }
        cJSON_AddNumberToObject(root, "passband_hz", (double)bw);

        /* ⭐ THE PASSBAND EDGES THEMSELVES, FROM THE ONE FUNCTION THAT KNOWS.
         *
         * The browser worked them out again and got DIGITAL WRONG AT BOTH ENDS:
         * it treated DiGi as USB, drawing 200..200+FW, where the QMX uses one
         * fixed 150..3200 filter for digital modes AND reports FW; as that
         * filter's TOP EDGE rather than its width. So in FT8 the Tab5 drew
         * 150..3200 and the page drew 200..3400 - which is the other half of
         * Samuel W7STF's "the pass-band filter being centered on the Tab5, but
         * totally in a different place on the Web-UI" (#342), the half the zoom
         * viewport fix did not touch.
         *
         * Sent, not derived. Same rule as the CW line, the spot filter and the
         * viewport: one implementation, and the page draws what it is told. */
        int32_t pb_lo = 0, pb_hi = 0;
        ui_get_passband_edges_hz(&pb_lo, &pb_hi);
        cJSON_AddNumberToObject(root, "pb_lo_hz", (double)pb_lo);
        cJSON_AddNumberToObject(root, "pb_hi_hz", (double)pb_hi);
    }

    /* The dB scale and its round gridline values, from util/db_gridlines.c -
     * the same numbers the Tab5 prints up its right-hand edge. The page had
     * -40/-60/-80/-100/-120 baked in, which stops being true the moment the
     * dB-range sliders move; that is exactly the bug db_gridlines.c was written
     * to fix on the Tab5 (Samuel W7STF, v1.8.3) and the browser never got it. */
    {
        float db_lo = 0, db_hi = 0;
        ui_get_db_range(&db_lo, &db_hi);
        cJSON_AddNumberToObject(root, "db_lo", (double)db_lo);
        cJSON_AddNumberToObject(root, "db_hi", (double)db_hi);
        float lines[DB_SCALE_MAX_LBLS];
        int nl = db_gridlines_build(db_lo, db_hi, DB_SCALE_MAX_LBLS, lines);
        cJSON *arr = cJSON_AddArrayToObject(root, "db_lines");
        if (arr)
            for (int i = 0; i < nl; i++)
                cJSON_AddItemToArray(arr, cJSON_CreateNumber((double)lines[i]));
    }

    /* The zoom steps the Tab5 offers. The page's own list was already one short
     * - {1,2,4,8,16} against {1,2,4,8,16,24} - so x24 could not be selected from
     * the browser at all. */
    {
        const float *zp = NULL;
        int nz = ui_zoom_presets(&zp);
        cJSON *arr = cJSON_AddArrayToObject(root, "zoom_steps");
        if (arr && zp)
            for (int i = 0; i < nz; i++)
                cJSON_AddItemToArray(arr, cJSON_CreateNumber((double)zp[i]));
    }

    float peak_dbm = -999.0f;
    int vfo_bin = ((ui_get_if_bin_shift(DSP_FFT_SIZE) % DSP_FFT_SIZE) + DSP_FFT_SIZE) % DSP_FFT_SIZE;
    if (dsp_get_peak_dbm_around_vfo(vfo_bin, 64, &peak_dbm) == ESP_OK)
        cJSON_AddNumberToObject(root, "signal_dbm", (double)peak_dbm);
    else
        cJSON_AddNullToObject(root, "signal_dbm");

    cJSON_AddNumberToObject(root, "zoom",        (double)ui_get_zoom_factor());
    cJSON_AddNumberToObject(root, "pan_bins",    (double)ui_get_pan_offset_bins());
    /* The still-display SETTING, not the viewport it produces. The viewport
     * above says where the window is NOW; the band-plan drag has to predict
     * where it will be after the commit, and that depends on whether the view
     * holds or follows. It was only in /api/settings, which the panadapter page
     * never reads - so the browser's strip could not mirror ui.c's. */
    cJSON_AddBoolToObject(root, "still_view", ui_get_still_view());

    /* THE VIEWPORT, so the browser stops deriving its own (#298 phase 5).
     *
     * index.html computes `panHz = lastPanBins * HZ_PER_BIN` in six separate
     * places and masks a centre bin with `& (SPEC_W - 1)`. That is the pan
     * ROUNDED TO A WHOLE FFT BIN - the number the Tab5 itself stopped using on
     * 2026-08-31 because it made every overlay step in 46.875 Hz jumps - and
     * that mask is the same modulo wrap that was #297.
     *
     * So the browser is a THIRD mapping carrying both faults we just fixed.
     * pan_view.h's rule applies to it as much as to the waterfall: one mapping,
     * or they drift. It cannot run pan_view.c, but it does not need to - given
     * these four numbers the only arithmetic left is a linear interpolation
     * across the width.
     *
     * It also makes the still display free on the browser: it draws whatever
     * viewport it is told, so it follows the Tab5 with no notion of stillness
     * at all.
     *
     * view_* is what is on screen; cap_* is what the radio can hear. A column
     * outside cap_* is frequency that does not exist and must be drawn as
     * visibly empty, never filled by wrapping. */
    {
        pan_view_cfg_t pvc;
        pan_view_t     pv;
        /* ⭐ THE VIEWPORT GOES OUT ON BOTH PATHS; ONLY THE BIN MAPPING IS
         * CONDITIONAL. This whole block used to sit inside the
         * ui_pan_view_current() test, which declines while the zoom FFT is
         * driving - so above zoom x1 the browser was sent NO axis at all and
         * fell back to a dial-centred guess. Samuel W7STF reported the four
         * consequences separately (#342 #343 #344 #346); see ui.c's
         * ui_screen_view_hz() for the full account.
         *
         * The distinction is real, not a workaround: which frequencies are on
         * screen is knowable on either path (ui_view_lo_now() is explicitly
         * "whichever FFT is driving the display"), while which BIN a frequency
         * lands in is not, because dsp_set_zoom() has mixed the pan target to
         * DC. So the page always gets lo/hi/span, and cap_lo/cap_hi, if_offset and n_bins -
         * which exist only to map Hz to a bin - still appear only when they
         * mean something. The page already guards on if_offset_hz being
         * undefined before using them. */
        {
            int64_t vlo = 0;
            int32_t vspan = 0;
            ui_screen_view_hz(&vlo, &vspan);
            if (vspan > 0) {
                cJSON_AddNumberToObject(root, "view_lo_hz", (double)vlo);
                cJSON_AddNumberToObject(root, "view_hi_hz", (double)(vlo + vspan));
                cJSON_AddNumberToObject(root, "span_hz",    (double)vspan);
            }
        }
        if (ui_pan_view_current(&pvc, &pv, DSP_FFT_SIZE)) {
            cJSON_AddNumberToObject(root, "cap_lo_hz",  (double)pv.cap_lo_hz);
            cJSON_AddNumberToObject(root, "cap_hi_hz",  (double)pv.cap_hi_hz);
            /* Sent, not re-derived. It is IF_OFFSET_HZ plus the CW centre plus
             * the per-unit trim minus RIT, and a browser rebuilding that from
             * four separate fields is one more place for the two screens to
             * disagree - which is the entire failure this phase exists to end. */
            cJSON_AddNumberToObject(root, "if_offset_hz", (double)pvc.if_offset_hz);
            cJSON_AddNumberToObject(root, "n_bins",       (double)pvc.n_bins);
        }
        /* Absent while the zoom FFT is driving the display - pan_view does not
         * describe that path. A browser must treat missing fields as "keep
         * using what you had", never as zero. */
    }

    /* HOW STALE THE SPECTRUM IS, in audio pairs still queued ahead of the FFT.
     *
     * Measuring rather than assuming: the ring HOLDS 341 ms but is normally
     * drained continuously, so the real figure could be a tenth of that - and
     * the difference decides whether the tuning wriggle is worth a fix that
     * stamps every spectrum with its capture frequency. At 48 kHz, pairs/48
     * is milliseconds. */
    /* The FT8/FT4 calling frequencies, sent ONLY when asked for (?presets=1).
     * The list never changes, so putting it in a 1 Hz poll would spend ~300 B/s
     * on this link for ever - the same reason the spots array is versioned. The
     * browser asks once when it builds the dropdown. */
    {
        char q[96];
        if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK &&
            httpd_query_key_value(q, "presets", (char[4]){0}, 4) == ESP_OK) {
            /* One array per sub-mode. JS8's is sent only when the protocol is
             * implemented, so a build that cannot do JS8 does not offer it -
             * the same rule the Tab5's own column follows. */
            static const struct { ft8_op_mode_t mode; const char *key; } kPresetSets[] = {
                { FT8_OP_MODE_FT8, "ft8_presets" },
                { FT8_OP_MODE_FT4, "ft4_presets" },
                { FT8_OP_MODE_JS8, "js8_presets" },
            };
            for (unsigned k = 0; k < sizeof(kPresetSets)/sizeof(kPresetSets[0]); k++) {
                if (kPresetSets[k].mode == FT8_OP_MODE_JS8 &&
                    !ftx_protocol_is_implemented(FTX_PROTOCOL_JS8)) continue;
                int n = 0;
                const ft8_preset_t *pl = ft8_preset_list(kPresetSets[k].mode, &n);
                cJSON *arr = cJSON_AddArrayToObject(root, kPresetSets[k].key);
                for (int i = 0; i < n; i++) {
                    /* ⛔ ONLY BANDS THE RADIO HAS (Brian WA6JFK, 2026-10-04).
                     * The Tab5's own column does this already
                     * (build_preset_column: "renders only the bands that
                     * appear in the live CAT band list"); this list did not,
                     * so the browser offered 12/10/6 m on a radio without
                     * them and set_band then sent an FA the QMX cannot
                     * tune. */
                    if (!cat_radio_has_band(pl[i].band)) continue;
                    cJSON *o = cJSON_CreateObject();
                    cJSON_AddStringToObject(o, "band", pl[i].band);
                    cJSON_AddNumberToObject(o, "hz",   (double)pl[i].freq_hz);
                    cJSON_AddItemToArray(arr, o);
                }
            }
            /* ⛔ THE ACTIVATION PROGRAMMES COME FROM THE DEVICE TOO. The page
             * used to carry its own two-entry list and a `type === 2 ? SOTA :
             * POTA` test, so a WWFF or IOTA session would have been labelled
             * POTA in the browser while the Tab5 showed the truth - the same
             * Tab5/web parity class as T82, T83 and T107. One table, in
             * settings.c, served here. */
            {
                cJSON *acts = cJSON_AddArrayToObject(root, "act_types");
                for (uint8_t t = 1; t < settings_activation_type_count(); t++) {
                    const char *sig = t == SETTINGS_ACT_OTHER
                        ? settings_activation_other_label()
                        : settings_activation_sig_name_for(t);
                    if (!sig) continue;
                    cJSON *o = cJSON_CreateObject();
                    cJSON_AddNumberToObject(o, "id",   (double)t);
                    cJSON_AddStringToObject(o, "sig",  sig);
                    const char *hint = settings_activation_ref_hint(t);
                    cJSON_AddStringToObject(o, "hint", hint ? hint : "");
                    cJSON_AddItemToArray(acts, o);
                }
            }
        }
    }

    cJSON_AddNumberToObject(root, "audio_backlog_pairs",
                            (double)audio_ring_backlog_pairs());
    /* Which CW filter widths the RADIO offers (#350, Uwe DL8UG). 0 = it did not
     * say, or says none - and then BOTH screens must show all eight, never an
     * empty list. See cat.c for why zero is a real state and not just a guard. */
    cJSON_AddNumberToObject(root, "cw_filter_mask", (double)cat_cw_filter_mask());
    cJSON_AddNumberToObject(root, "cw_pitch_hz", (double)ui_get_cw_pitch_hz());
    /* The tune-snap grid, in /api/status and not only in the settings form.
     * The browser hardcoded 250 Hz for SSB in tuneSnapHz() and never read
     * the setting at all, so "Tune snap" moved the Tab5 and did nothing in
     * the browser - the operator found it with the mouse wheel. A setting
     * the device obeys and the page ignores is the web/Tab5 parity class
     * this file already carries several notes about. */
    cJSON_AddNumberToObject(root, "tune_snap_hz", (double)settings_get_tune_snap_hz());
    cJSON_AddNumberToObject(root, "if_cal_hz",   (double)ui_get_if_cal_hz());
    // RIT offset in Hz, 0 = off. Radio state, so the browser and the Tab5 pill show
    // the same number and the browser can draw the marker in the same place.
    cJSON_AddNumberToObject(root, "rit_hz",      (double)cat_get_rit_hz());

    // POTA/SOTA activation session. Sent on every poll because the hazard this
    // feature has is FORGETTING one is running - every QSO logged meanwhile claims
    // a reference - so the browser must be able to say so unprompted, exactly as
    // the Tab5's bottom bar does.
    //
    // The contact count comes from adif_log_count_activation(), which walks the log
    // file, so it is cached for ACT_COUNT_TTL_US rather than run at 1 Hz on the
    // httpd task. Only computed while a session is actually running.
    {
        cJSON *act = cJSON_AddObjectToObject(root, "activation");
        uint8_t at = settings_get_activation_type();
        char aref[24] = "";
        settings_get_activation_ref(aref, sizeof aref);
        cJSON_AddNumberToObject(act, "type", (double)at);
        /* The name, not just the id: the browser must never translate one
         * itself (see act_types above). Empty when nothing is running. */
        {
            const char *sig = settings_activation_sig_name_for(at);
            cJSON_AddStringToObject(act, "sig", sig ? sig : "");
        }
        cJSON_AddNumberToObject(act, "need", (double)settings_activation_target());
        cJSON_AddStringToObject(act, "ref", aref);
        if (at != 0 && aref[0]) {
            static const int64_t ACT_COUNT_TTL_US = 10 * 1000 * 1000;
            static int64_t s_act_count_at = 0;
            static int     s_act_count    = 0;
            static char    s_act_count_ref[24] = "";
            int64_t now = esp_timer_get_time();
            if (s_act_count_at == 0 || now - s_act_count_at > ACT_COUNT_TTL_US ||
                strcmp(s_act_count_ref, aref) != 0) {
                s_act_count = adif_log_count_activation(aref);
                s_act_count_at = now;
                snprintf(s_act_count_ref, sizeof s_act_count_ref, "%s", aref);
            }
            cJSON_AddNumberToObject(act, "qsos", (double)s_act_count);
        }
    }
    cJSON_AddBoolToObject  (root, "flat_mode",   ui_get_flat_mode());
    // Waterfall colourisation, so the browser can paint the SAME picture instead of
    // inventing its own. In the 1 Hz status poll rather than only in /api/settings
    // because that is fetched when the settings form opens - these four need to
    // follow a slider dragged on the Tab5 itself, within a second, which is the
    // whole point of them being here. Four small numbers.
    {
        SETTINGS_ON_HEAP(ws);
        settings_load_all(ws);
        cJSON *w = cJSON_AddObjectToObject(root, "wf");
        cJSON_AddNumberToObject(w, "black",    ws->wf_black_db);
        cJSON_AddNumberToObject(w, "contrast", ws->wf_contrast_db);
        // PERCENT, not a fraction - named so, because the stored setting is 0..100
        // while render_waterfall_set_floor_blend() takes 0..1 and both of its
        // callers divide by 100. I got this wrong once by sending it as "blend".
        cJSON_AddNumberToObject(w, "blend_pct", ws->wf_floor_blend);
        cJSON_AddNumberToObject(w, "cmap",     ws->colormap_idx);
        // The spectrum EMA the operator controls. render.c applies this to the raw
        // spectrum before the Tab5 renders anything, so the browser has to apply it
        // too or it is drawing a noisier picture from the same data - and the
        // smoothing slider does nothing there.
        cJSON_AddNumberToObject(w, "ema_pct",  (int)(ws->ema_alpha * 100.0f + 0.5f));
    }
    cJSON_AddNumberToObject(root, "utc_epoch",   (double)time(NULL));
    // What is maintaining the clock - same authority the Tab5's bottom-bar
    // "UTC(NTP)"/"UTC(QMX)" suffix shows, so the two labels can never disagree.
    {
        // SNTP is reported as NTP UNCONDITIONALLY, exactly as status.c does.
        // This used to read "GPS" whenever the remembered GPS verdict was set -
        // but the effective source is SNTP precisely when GPS is NOT live, so
        // that printed GPS at the moment the radio carrying the GPS was absent.
        // That is Don N2VGU's 2026-08-09 report, and it was fixed on the Tab5
        // while this copy of the same decision was missed: the browser went on
        // claiming GPS accuracy with the QMX unplugged. Found 2026-08-09 while
        // verifying the Tab5 fix from a screenshot. The comment above once said
        // these two labels "can never disagree" - they had already diverged,
        // which is the argument for deriving the string in ONE place.
        time_sync_source_t ts = time_sync_get_effective_source();
        /* "U-GPS" for a receiver on the Tab5 (PORT.A Unit GPS or the M-Bus
         * Module GPS), "GPS" only for the QMX's own - the operator asked for
         * the two to be distinguishable, 2026-10-08. The browser prints this
         * string verbatim inside UTC(...), so there is no JS side to change.
         * The other two copies of this switch are in util/status.c (bottom
         * bar) and ui/ft8_time_modal.c. */
        const char *tsn = ts == TIME_SOURCE_UNIT_GPS ? "U-GPS"
                        : ts == TIME_SOURCE_SNTP   ? "NTP"
                        : ts == TIME_SOURCE_QMX    ? (time_sync_qmx_gps_confirmed() ? "GPS" : "QMX")
                        : ts == TIME_SOURCE_RTC    ? "RTC"
                        : ts == TIME_SOURCE_FT8    ? "FT8"
                        : ts == TIME_SOURCE_MANUAL ? "manual" : "none";
        cJSON_AddStringToObject(root, "time_src", tsn);
    }
    cJSON_AddNumberToObject(root, "qso_count",   (double)adif_log_count());
    cJSON_AddNumberToObject(root, "qso_archived", (double)adif_log_archived_count());   // on the SD card (rotation)
    {
        SETTINGS_ON_HEAP(cfg);
        settings_load_all(cfg);
        cJSON_AddBoolToObject(root, "qrz_key_set", cfg->qrz_api_key[0] != '\0');
        cJSON_AddBoolToObject(root, "qrz_lu_creds_set", cfg->qrz_lookup_user[0] != '\0' && cfg->qrz_lookup_pass[0] != '\0');
        cJSON_AddBoolToObject(root, "hamqth_creds_set", cfg->hamqth_user[0] != '\0' && cfg->hamqth_pass[0] != '\0');
        cJSON_AddStringToObject(root, "hamqth_state", state_lookup_hamqth_status());
        cJSON_AddBoolToObject(root, "eqsl_creds_set", cfg->eqsl_user[0] != '\0' && cfg->eqsl_pswd[0] != '\0');
        cJSON_AddBoolToObject(root, "cloudlog_set", cfg->cloudlog_url[0] != '\0' && cfg->cloudlog_key[0] != '\0');
        cJSON_AddBoolToObject(root, "lotw_ready", lotw_cert_present() && cfg->lotw_dxcc[0] != '\0');
        cJSON_AddBoolToObject(root, "gpio_busy", gpio_relay_busy());
    /* ⛔ Settings could not be opened: NOTHING the operator changes will be
     * kept, on either surface. Served so the browser can say so too - the
     * Tab5 toast at boot is invisible from another room, which is the split
     * this project keeps relearning. Sergei AA1SL, issue #21. */
    if (!settings_persist_ok()) cJSON_AddBoolToObject(root, "no_persist", true);
        // The power-cycle sequence runs on its own timers, well outside the
        // 1 Hz cadence of this poll, so the web UI cannot watch a "busy" flag
        // like the plain Pulse button does - it has to be told what the
        // sequence is doing. OK/FAILED are latched on the device (see
        // gpio_relay_power_cycle_status()'s header comment) until the next
        // run starts; the browser diffs against the last value it saw so it
        // shows a result exactly once regardless of which poll catches it.
        {
            const char *pc = "idle";
            switch (gpio_relay_power_cycle_status()) {
            case GPIO_PC_RUNNING: pc = "running"; break;
            case GPIO_PC_OK:      pc = "ok";      break;
            case GPIO_PC_FAILED:  pc = "failed";  break;
            default: break;
            }
            cJSON_AddStringToObject(root, "gpio_pc", pc);
        }
        /* #333: the spot lane tags each label with its mode unless the mode
           filter is on - with the filter on every label is your own mode and
           a tag would be noise on all of them. The browser draws the same
           lane and needs the same flag; cfg is already loaded here. */
        cJSON_AddBoolToObject(root, "spots_mode_filter", cfg->spots_mode_filter);
        /* #302: the page's fmtHz() mirrors this, so both screens punctuate a
           frequency the same way without the browser having to fetch settings. */
        cJSON_AddNumberToObject(root, "freq_sep_style", (double)cfg->freq_sep_style);
        // The relay's wiring, so the web form comes back showing the pin and
        // polarity this station is actually wired for instead of resetting to
        // GP53/HIGH/1000 ms on every page load (Randy N4OPI, 2026-09-06).
        {
            uint8_t  rpin = 53; bool rlevel = true; uint16_t rms = 1000;
            settings_get_gpio_relay(&rpin, &rlevel, &rms);
            cJSON *relay = cJSON_CreateObject();
            cJSON_AddNumberToObject(relay, "pin", rpin);
            cJSON_AddNumberToObject(relay, "level", rlevel ? 1 : 0);
            cJSON_AddNumberToObject(relay, "ms", rms);
            cJSON_AddBoolToObject(relay, "solo", settings_get_gpio_relay_solo());
            cJSON_AddItemToObject(root, "relay", relay);
        }
        /* PORT.A: two facts that must never be conflated. "mode" is what the
         * CABLE is (relay or unit_gps); "gps" is what the receiver is doing,
         * and is only present when the mode says there is a receiver at all -
         * a relay board reporting gps.state "OFF" would read as a fault the
         * operator cannot fix, because they never chose Unit GPS. */
        {
            cJSON *port = cJSON_CreateObject();
            bool is_unit_gps = cfg->port_a_mode == PORT_A_MODE_UNIT_GPS;
            cJSON_AddStringToObject(port, "mode", is_unit_gps ? "unit_gps" : "relay");
            if (is_unit_gps) {
                cJSON *gps = cJSON_CreateObject();
                cJSON_AddStringToObject(gps, "state", unit_gps_state_name(unit_gps_state()));
                /* UINT32_MAX means "no fix has ever been accepted this
                 * session"; sent as the number it is, because the browser's
                 * rule is the firmware's rule (age < UNIT_GPS_FRESH_MS) and
                 * inventing a second spelling of "never" invites a second
                 * freshness test. */
                cJSON_AddNumberToObject(gps, "age_ms", (double)unit_gps_age_ms());
                cJSON_AddItemToObject(port, "gps", gps);
            }
            cJSON_AddItemToObject(root, "port", port);
        }

        /* Which input this session is actually listening to, and - separately
         * - which one is STORED. They differ exactly when the operator has
         * changed the source and not yet restarted, and that is the case a
         * page has to be able to show. Reporting only one of them is what
         * would make a selector lie. */
        {
            cJSON *src = cJSON_CreateObject();
            uint8_t stored = cfg->rx_source;
            cJSON_AddStringToObject(src, "stored", rx_source_str(stored));
            cJSON_AddStringToObject(src, "running",
                line_in_running() ? "line_in" : "qmx_usb");
            cJSON_AddBoolToObject(src, "restart_required",
                (stored == RX_SOURCE_LINE_IN) != line_in_running());
            cJSON_AddNumberToObject(src, "line_in_gain_db",
                (double)cfg->line_in_gain_db);
            /* Only while the jack is the running source: a peak level from a
             * codec that is not open would be a number with no meaning. */
            if (line_in_running()) {
                cJSON_AddNumberToObject(src, "line_in_peak_dbfs",
                    (double)line_in_peak_dbfs());
                /* The peak alone cannot show clipping - past full scale it
                 * parks at 0 dBFS and reads like a strong clean signal. */
                cJSON_AddNumberToObject(src, "line_in_clipped",
                    (double)line_in_clip_count());
            }
            cJSON_AddItemToObject(root, "rx_source", src);
        }

        /* M-Bus GNSS (Module GPS v2.1). It does not use port_a_mode, so it
         * cannot live inside "port" - and until 2026-10-08 it was reported
         * NOWHERE, which is the day it first went on hardware and the serial
         * log was the only readout. Present only while the receiver is
         * running, so a bench with no module attached says nothing rather
         * than showing a fault the operator cannot act on.
         *
         * rx_bytes and rx_lines are the TEMPORARY INSTRUMENT from
         * unit_gps.c: 0 bytes means nothing on the pin, bytes with 0 lines
         * means the wrong baud. Drop them with the instrument. */
        if (unit_gps_running()) {
            cJSON *g = cJSON_CreateObject();
            cJSON_AddStringToObject(g, "state", unit_gps_state_name(unit_gps_state()));
            cJSON_AddNumberToObject(g, "age_ms", (double)unit_gps_age_ms());
            cJSON_AddNumberToObject(g, "rx_gpio", unit_gps_rx_gpio());
            cJSON_AddNumberToObject(g, "baud", unit_gps_baud());
            cJSON_AddNumberToObject(g, "rx_bytes", (double)unit_gps_rx_bytes());
            cJSON_AddNumberToObject(g, "rx_lines", (double)unit_gps_rx_lines());
            cJSON_AddItemToObject(root, "gnss", g);
        }

        // Band-plan for the current band — whole-band strip on the web UI,
        // mirrors update_bandplan_strip() in ui.c. Null if the VFO isn't inside
        // a known amateur band (e.g. way off-band). Sent every status poll (no
        // new endpoint/poller — the web httpd is fragile under extra load).
        bandplan_region_t reg = bandplan_effective_region(
            (bandplan_region_t)cfg->bandplan_region, cfg->my_grid);
        const bp_seg_t *segs = NULL;
        int nseg = bandplan_get_segments(cat_get_frequency(), reg, &segs);
        if (nseg > 0 && segs) {
            cJSON *bp = cJSON_AddObjectToObject(root, "bandplan");
            cJSON_AddNumberToObject(bp, "lo", (double)segs[0].lo_hz);
            cJSON_AddNumberToObject(bp, "hi", (double)segs[nseg - 1].hi_hz);
            cJSON *sarr = cJSON_AddArrayToObject(bp, "segs");
            for (int i = 0; i < nseg; i++) {
                cJSON *sg = cJSON_CreateObject();
                cJSON_AddNumberToObject(sg, "lo", (double)segs[i].lo_hz);
                cJSON_AddNumberToObject(sg, "hi", (double)segs[i].hi_hz);
                char cbuf[8];
                snprintf(cbuf, sizeof(cbuf), "%06lX",
                         (unsigned long)bandplan_seg_color(segs[i].type));
                cJSON_AddStringToObject(sg, "c", cbuf);
                cJSON_AddStringToObject(sg, "l", bandplan_seg_label(segs[i].type));
                cJSON_AddItemToArray(sarr, sg);
            }
        } else {
            cJSON_AddNullToObject(root, "bandplan");
        }

        // Live spots for the browser's own spectrum, from the SAME store the
        // Tab5 lane draws from (net/spots.c) - so the two can never disagree
        // about who is on the air. Rides this status poll for the same reason
        // the band-plan does: no new endpoint, no new poller.
        //
        // Scoped to the band, not to the browser's visible window: the window is
        // the browser's own business (it zooms and pans without telling us), and
        // the band scope is also what the off-screen counts need. Same reasoning
        // as the Tab5 lane, which counts per band rather than across all of HF.
        //
        // Only while the panadapter is on screen. In FT8 the browser hides the
        // spectrum anyway, so this would be payload nobody draws.
        // Band for the spots, from the DIAL rather than the CAT poll (see
        // ui_get_dial_freq_hz): with the radio off, cat reads 0 while the Tab5
        // is still showing 20 m with a full lane of spots on it. Keyed to cat,
        // the browser would show an empty band under a Tab5 that is showing
        // twenty stations - the disagreement this whole payload exists to avoid.
        const bp_seg_t *sp_segs = segs;
        int sp_nseg = nseg;
        if (sp_nseg <= 0) {
            uint32_t dial = ui_get_dial_freq_hz();
            if (dial) sp_nseg = bandplan_get_segments(dial, reg, &sp_segs);
        }
        if (spots_any_source_enabled() && sp_nseg > 0 && sp_segs && !ft8_screen_view_is_active()) {
            // The spot store changes only when a source refreshes (POTA every few
            // minutes), but this poll runs every second. Sending ~6 KB of
            // unchanged JSON 60 times a minute on a link this fragile is exactly
            // the kind of load that has wedged the web server before, so the
            // browser sends back the version it already has (?sv=N) and gets the
            // array only when it is stale. spots_v is ALWAYS sent, so "no spots
            // key" is never ambiguous: it means "you are up to date".
            uint32_t sv = spots_version();
            /* ⛔ THE VERSION HAS TO COVER THE FILTER, NOT JUST THE STORE.
             * The array now depends on the radio's MODE as well as on the spot
             * store, and spots_version() only moves when a source refreshes. So
             * a mode change would have left the browser holding the previous
             * mode's spots until POTA next updated - minutes of a lane that
             * quietly disagrees with the Tab5, which is the very fault being
             * fixed here. Folding the filter state and the mode into the
             * version makes a mode change invalidate the cache by itself. */
            if (cfg->spots_mode_filter)
                sv = sv * 8u + (uint32_t)spot_mode_from_cat(cat_get_mode_str()) + 4u;
            cJSON_AddNumberToObject(root, "spots_v", (double)sv);
            char qbuf[64] = {0}, svbuf[16] = {0};
            bool want = true;
            if (httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) == ESP_OK &&
                httpd_query_key_value(qbuf, "sv", svbuf, sizeof(svbuf)) == ESP_OK &&
                svbuf[0] && (uint32_t)strtoul(svbuf, NULL, 10) == sv) {
                want = false;
            }
          if (want) {
            // ~48 B per spot: too big for the httpd task's stack (CLAUDE.md -
            // task stacks on this board are tiny), and under the 16 KB that
            // plain malloc would force into internal RAM, so ask for PSRAM.
            //
            // 96, not 64: a busy 20 m afternoon put 64 on ONE band, which is the
            // cap - i.e. it was already truncating, the same way SPOTS_MAX's
            // first cut did (see spots.h). The count that was found is sent as
            // spots_total regardless, so a truncation can never be silent.
            /* ⛔ SPOTS_MAX, THE SAME CAP THE TAB5 USES - not a number of its
             * own. This was 96 while spots_lane.c took 200 from the same store
             * over the same band range, so on a busy band the browser was
             * working from a TRUNCATED list: the operator photographed both
             * screens seconds apart on 20 m CW and the Tab5 showed six spots
             * and "106 >" where the page showed three and "82 >".
             *
             * The comment above spots_lane.c's own query records him reporting
             * this same class on 2026-08-09 - "the off-screen arrows disagreed,
             * and the two never showed the same overview". A second cap is a
             * second rule, and two rules is what that fixed.
             *
             * The payload only grows on a band that actually has more than 96,
             * and it is sent at most once per spot-store refresh thanks to ?sv,
             * not once a second. */
            const int MAXSP = SPOTS_MAX;
            spot_t *sp = heap_caps_malloc(sizeof(spot_t) * MAXSP,
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (sp) {
                int ns = spots_get_in_range(sp, MAXSP, sp_segs[0].lo_hz, sp_segs[sp_nseg - 1].hi_hz);
                /* The SAME mode filter the Tab5's lane applies (spots_lane.c).
                 * It used to be applied only there, so with "Mode filter the
                 * spots" on the Tab5 dropped every spot that was not your mode
                 * while this array still carried all of them - two visibly
                 * different lanes from one setting. Filtering here rather than
                 * in the page keeps ONE rule: a second copy in JavaScript is
                 * exactly what produced the difference. */
                if (cfg->spots_mode_filter) {
                    spot_mode_t want = spot_mode_from_cat(cat_get_mode_str());
                    if (want != SPOT_MODE_OTHER) {
                        int keep = 0;
                        for (int i = 0; i < ns; i++)
                            if (sp[i].mode == want || sp[i].mode == SPOT_MODE_OTHER)
                                sp[keep++] = sp[i];
                        ns = keep;
                    }
                }
                cJSON *sarr = cJSON_AddArrayToObject(root, "spots");
                int64_t now = (int64_t)time(NULL);
                for (int i = 0; i < ns; i++) {
                    cJSON *o = cJSON_CreateObject();
                    cJSON_AddStringToObject(o, "c", sp[i].call);
                    if (sp[i].ref[0]) cJSON_AddStringToObject(o, "r", sp[i].ref);
                    cJSON_AddNumberToObject(o, "f", (double)sp[i].freq_hz);
                    cJSON_AddStringToObject(o, "m",
                        sp[i].mode == SPOT_MODE_CW   ? "cw"   :
                        sp[i].mode == SPOT_MODE_SSB  ? "ssb"  :
                        sp[i].mode == SPOT_MODE_DIGI ? "digi" : "");
                    /* R007: the feed said RTTY. "m" stays "digi" so every
                     * existing filter is unchanged; the RTTY page keys on this. */
                    if (sp[i].rtty) cJSON_AddNumberToObject(o, "ry", 1);
                    // The browser only asks "is this RBN?" (anything else gets the
                    // activation colour), so naming SOTA here needs no browser
                    // change - but calling a summit "pota" in the API would be a
                    // plain untruth for anything else reading it.
                    cJSON_AddStringToObject(o, "s",
                        sp[i].source == SPOT_SRC_RBN  ? "rbn"  :
                        sp[i].source == SPOT_SRC_SOTA ? "sota" : "pota");
                    // Age in seconds, so the browser can fade exactly as the Tab5
                    // does without needing the clocks to agree.
                    int age = (int)(now - sp[i].heard_unix);
                    cJSON_AddNumberToObject(o, "a", age < 0 ? 0 : age);
                    // Worked on THIS band - the whole point of the grey state.
                    cJSON_AddBoolToObject(o, "w",
                        sp[i].call[0] && adif_log_contains_call_on_band(sp[i].call, sp[i].freq_hz));
                    cJSON_AddItemToArray(sarr, o);
                }
                cJSON_AddNumberToObject(root, "spots_total", ns);
                heap_caps_free(sp);
            }
          }
        }
    }
    // How the last deferred CW/SSB Tune ended - the Tab5 toast's own words. The
    // cw_tune action answers "listening" when the band is quiet, and the move
    // (or the give-up) happens seconds later; without this the web never heard
    // it (Ralph DL1HR, 2026-11-10). See ui_tune_outcome().
    {
        char tmsg[72];
        uint32_t tseq = ui_tune_outcome(tmsg, sizeof(tmsg));
        if (tseq) {
            cJSON *to = cJSON_AddObjectToObject(root, "tune_out");
            cJSON_AddNumberToObject(to, "seq", tseq);
            cJSON_AddStringToObject(to, "msg", tmsg);
        }
    }
    // Web tune session: live power/SWR while active. There is deliberately NO
    // stand-down-if-the-radio-left-TUNE check here - see below.
    if (s_web_tune_active) {
        cJSON *tn = cJSON_AddObjectToObject(root, "tune");
        float pw = 0, swr = 0;
        cat_pwr_swr_async_read(&pw, &swr);
        cJSON_AddNumberToObject(tn, "watts", pw);
        cJSON_AddNumberToObject(tn, "swr",   swr);
        // Seconds left on the safety timeout. Randy N4OPI asked to be able to
        // watch power and SWR without keeping the Radio menu open; a tune that
        // stops on its own needs to say when, or the readout going still reads
        // as the page having frozen. Clamped at 0 - the timer callback and this
        // read are on different tasks, so the last poll before the stop lands
        // can legitimately compute a negative.
        int64_t left_us = WEB_TUNE_LIMIT_US - (esp_timer_get_time() - s_web_tune_started_us);
        cJSON_AddNumberToObject(tn, "secs", left_us > 0 ? (int)((left_us + 999999) / 1000000) : 0);
    }
    // Bluetooth, mirroring the Tab5's bottom-bar glyph: "the radio is up" and
    // "something is actually connected" are separate facts.
    // "en" reports the RADIO, not the setting. It used to be ANDed with
    // bt_mouse_en, which meant unticking the box reported Bluetooth off while
    // NimBLE was still running - the setting only takes effect at the next boot
    // (#270, Don N2VGU). "pending" is the disagreement, so a browser can say a
    // restart is owed rather than leaving the operator to notice.
    {
        SETTINGS_ON_HEAP(bs);
        settings_load_all(bs);
        cJSON *bt = cJSON_AddObjectToObject(root, "bt");
        cJSON_AddBoolToObject(bt, "en",      bt_hid_mouse_started());
        cJSON_AddBoolToObject(bt, "conn",    hid_cursor_present());
        cJSON_AddBoolToObject(bt, "want",    bs->bt_mouse_en);
        cJSON_AddBoolToObject(bt, "pending", bs->bt_mouse_en != bt_hid_mouse_enabled_at_boot());
    }
    // TEMP INSTRUMENT (#282) - served so the SD contradiction can be checked
    // days later without a serial capture having been running. Reported ONLY
    // when something has actually been counted, so a healthy device stays
    // quiet and the object APPEARING is itself the signal.
    {
        sd_archive_instr_t si;
        sd_archive_instr_get(&si);
        if (si.handle_no_mount || si.park_reentered || si.unmount_calls ||
            si.mount_enter != si.mount_ok) {
            cJSON *sd = cJSON_AddObjectToObject(root, "sd_instr");
            cJSON_AddNumberToObject(sd, "boot",            si.boot_id);
            cJSON_AddNumberToObject(sd, "mount_enter",     si.mount_enter);
            cJSON_AddNumberToObject(sd, "mount_ok",        si.mount_ok);
            cJSON_AddNumberToObject(sd, "handle_no_mount", si.handle_no_mount);
            cJSON_AddNumberToObject(sd, "unmount_calls",   si.unmount_calls);
            cJSON_AddNumberToObject(sd, "park_set",        si.park_set);
            cJSON_AddNumberToObject(sd, "park_reentered",  si.park_reentered);
            cJSON_AddNumberToObject(sd, "first_anom_s",    si.first_anom_uptime_s);
            cJSON_AddNumberToObject(sd, "first_anom_boot", si.first_anom_boot);
        }
    }
    cJSON_AddBoolToObject(root, "tune_ok", cat_qmx_fw_at_least(1, 4, 0));
    // Paused = the operator has released the radio to its own menu. Everything
    // frequency-, mode- and decode-shaped in this payload is frozen while it is
    // true, so the browser needs to say so rather than show stale numbers as if
    // they were live.
    cJSON_AddBoolToObject(root, "paused", cat_user_pause_active());

    // Standing USB patches #7/#8 convert two IDF abort()s into survivable errors
    // and cannot log from the interrupt path, so they count (TODO #189). Both
    // stay 0 on a healthy device; a non-zero value means the device survived
    // something that used to reboot it - and, via TODO #74, used to take the
    // radio down with it. Here as well as in the diag log so it can be read
    // without a serial capture.
    cJSON *usbp = cJSON_AddObjectToObject(root, "usb_patch");
    if (usbp) {
        cJSON_AddNumberToObject(usbp, "chan_err_no_halt",  (double)g_qmx_usb_chan_err_no_halt);
        cJSON_AddNumberToObject(usbp, "unexpected_pipe_event", (double)g_qmx_usb_pipe_event_unexpected);
        /* Patch #9 (#314). Reported here as well as in the 10 s watchdog line
         * because a silent tolerant patch is indistinguishable from a missing
         * one - the whole argument of #189. */
        cJSON_AddNumberToObject(usbp, "buffer_parse_no_urb", (double)g_qmx_usb_buffer_parse_no_urb);
    }

    /* #329: how many times the LVGL event-chain guard refused to walk a
     * corrupt link. Non-zero means the ADIF-viewer crash class fired and was
     * survived rather than fixed - it is a DIAGNOSTIC, and it is reported here
     * for the same reason the USB patch counters are: a silent tolerant patch
     * reads exactly like a missing one (#189). Declared extern rather than in a
     * header because it is DEFINED inside patched managed_components/, so a
     * missing patch leaves this at 0 instead of failing the link... which it
     * would, so the definition below is the firmware-side fallback. */
    cJSON_AddNumberToObject(root, "lv_evt_bad", (double)qmx_lv_event_chain_bad);

    const esp_app_desc_t *app = esp_app_get_description();
    /* #313: two listeners died together with the stack alive underneath.
     *
     * ⛔ CACHED, and that is the point. The comment here used to claim the
     * probe "never holds enough of the table to cause what it measures" - it
     * did exactly that. sock_probe_free(6) holds up to SIX sockets at once,
     * this runs on EVERY /api/status, and a browser polls that at 1 Hz while
     * the bench idles with only five free. So every poll took the whole
     * remaining table for the length of the probe, and anything arriving in
     * that window would be refused with ENFILE - which is #313's signature.
     * At most one real probe per 10 s now; the number is a trend, not a
     * reading that has to be current to the millisecond. */
    cJSON_AddNumberToObject(root, "sockets_free", sock_probe_free_cached(6, 10000));
    cJSON_AddStringToObject(root, "tab5_fw",     app ? app->version : "");
    /* Why this boot started. Cheap (cached) and it answers the single most
     * expensive support question we have had - "it reboots on its own" - by
     * separating a brownout, which is the operator's supply, from a crash,
     * which is ours. Samuel W7STF lost days to that distinction being
     * invisible. See diag_log.h. */
    cJSON_AddStringToObject(root, "last_reset",  diag_log_reset_reason());

    int band_count = 0;
    const cat_band_entry_t *bands = cat_get_band_list(&band_count);
    cJSON *band_arr = cJSON_AddArrayToObject(root, "bands");
    for (int i = 0; i < band_count; i++) {
        cJSON *b = cJSON_CreateObject();
        cJSON_AddStringToObject(b, "name",      bands[i].name);
        cJSON_AddNumberToObject(b, "center_hz", (double)bands[i].center_hz);
        cJSON_AddItemToArray(band_arr, b);
    }

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return err;
}

/* ⛔ THE WSPR PAGE OWNS THE DIAL, AND THE BROWSER USED TO IGNORE THAT.
 *
 * On the Tab5 the top bar's Band, Mode, BW and Zoom are greyed out and inert
 * while the WSPR page is up (ui.c greys them on UI_MODE_WSPR), and
 * guide/wspr.md documents exactly that. The web page drew the same controls
 * grey and then acted on them anyway, because nothing here ever asked which
 * screen was in front.
 *
 * John W5JSS, 2026-10-12, v1.17.1: he picked 20 m from the browser's top row.
 * set_band wrote the band CENTRE - 14074000, the FT8 frequency - while WSPR
 * kept its own dial of 1.8366 MHz, so the radio was on 20 m FT8 while WSPR
 * carried on capturing and labelling its spots 160 m. No spots, a mismatch
 * warning he had to go and read on the glass, and his own signal reported on
 * a band he was not on. He also changed Mode from DiGi to LSB the same way.
 *
 * ⚠ THE GUIDE ALREADY DESCRIBED THIS FAILURE. It is written up as a
 * v1.12.0 bug where the top bar overlapped the WSPR panel and took the touch:
 * "picking a band from it wrote an FT8 frequency to the radio while WSPR
 * carried on capturing and labelling its spots with the band it thought it
 * was on." That was fixed on the TOUCH path only. The identical consequence
 * sat in the API for ten releases because the fix stopped at the instance.
 *
 * Decided by the operator 2026-10-13: REFUSE, as the Tab5 does - "nothing
 * else makes sense". Not redirect: a band change that silently moved the WSPR
 * dial would be a third behaviour for one control.
 *
 * ⭐ Freq is NOT guarded, deliberately. The guide says "Only Freq stays
 * live, so a beacon found off the standard dial frequency can still be chased
 * by typing it in", and that is a real operating need.
 *
 * It answers with a REASON rather than ok:false alone. A silent refusal is
 * what the greyed-but-live control already was. */
static bool wspr_owns_the_dial(httpd_req_t *req, cJSON *root, const char *what)
{
    if (ui_mode_get() != UI_MODE_WSPR) return false;
    /* 256, not 160: -Werror=format-truncation caught the longer wording
     * overflowing by ten bytes, which would have shipped a refusal whose
     * own JSON was cut mid-string. */
    char buf[256];
    snprintf(buf, sizeof(buf),
             /* ⚠ The advice has to fit ALL FOUR. The first wording said
              * "use the WSPR page's own band button", which is only true for
              * Band - that page has no Mode, BW or Zoom control at all. */
             "{\"ok\":false,\"error\":\"the WSPR page owns the dial - %s is "
             "inactive there, as it is on the Tab5. That page sets its own band; "
             "leave it to reach the panadapter's controls.\"}", what);
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, buf);
    return true;
}

/* A required numeric argument, or a refusal the caller can see.
 *
 * T67: {"action":"set_freq"} with no "hz" answered {"ok":true} and did
 * nothing. Every site of this class read the key with
 *
 *     cJSON *item = cJSON_GetObjectItem(root, "hz");
 *     if (cJSON_IsNumber(item)) { ...act... }
 *
 * with no else, and cmd_handler's tail sends {"ok":true} unconditionally - so
 * a caller that mistyped the key, or sent "7038600" as a string, got a success
 * indistinguishable from a tune. Six sites had it, not only set_freq:
 * set_freq, view_center, set_band, set_bw, set_zoom and set_rit. Swept
 * together, because fixing only the reported one leaves the other five to be
 * reported again.
 *
 * Answers 400 itself; the caller must free root and return ESP_FAIL. Actions
 * whose argument is genuinely OPTIONAL keep their ternary default and are
 * deliberately NOT routed through here. */
/* Free text for an ADIF field, from the browser: trimmed, capped at dst_sz - 1
 * BYTES without cutting a UTF-8 character in half, control characters dropped.
 * '<' and '>' become spaces: ADIF itself would carry them (fields are
 * length-prefixed), but adif_log_extract_field() finds a field by searching
 * for "<NAME:", and a remark containing "<CALL:" would be read as the call.
 * Checked on the host by test/log_free_text_harness.c. */
#include "util/log_free_text.h"

static bool cmd_num_arg(httpd_req_t *req, cJSON *root, const char *key, double *out)
{
    cJSON *item = cJSON_GetObjectItem(root, key);
    if (cJSON_IsNumber(item)) {
        *out = item->valuedouble;
        return true;
    }
    char msg[64];
    snprintf(msg, sizeof(msg), "%s required (number)", key);
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, msg);
    return false;
}

static esp_err_t cmd_handler(httpd_req_t *req)
{
    /* ⛔ THE WHOLE BODY, NOT THE FIRST 255 BYTES OF IT.
     *
     * This was `char buf[256]` and ONE httpd_req_recv(). Every command was
     * short enough until log_qso gained name, QTH and a remark (T179): the
     * first real test body was 290 bytes, the JSON was cut mid-string, and
     * the answer was a bare "bad json" - found 2026-11-10 on bench1 before it
     * shipped. A browser sends UTF-8, so 24 + 24 + 60 CHARACTERS of accented
     * text alone can be 400 bytes.
     *
     * Sized from Content-Length, on the heap (this task's stack is budgeted),
     * read in a loop because one recv may return less than was sent, and
     * refused with a reason above CMD_BODY_MAX rather than truncated. */
    enum { CMD_BODY_MAX = 1024 };
    /* Set where a display_lock() timed out and the action was NOT done. The
     * tail then answers ok:false instead of its unconditional ok:true - the
     * same silent drop as set_zoom (issue #34), swept for the other sites. */
    bool display_busy = false;
    if (req->content_len == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }
    if (req->content_len > CMD_BODY_MAX) {
        httpd_resp_set_status(req, "413 Payload Too Large");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"command too long (1024 bytes at most)\"}");
        return ESP_FAIL;
    }
    char *buf = malloc(req->content_len + 1);
    if (!buf) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_FAIL;
    }
    size_t got = 0;
    while (got < req->content_len) {
        int r = httpd_req_recv(req, buf + got, req->content_len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;   /* httpd's own retry rule */
        if (r <= 0) break;
        got += (size_t)r;
    }
    if (got < req->content_len) {
        free(buf);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }
    buf[got] = '\0';

    cJSON *root = cJSON_Parse(buf);
    free(buf);          /* cJSON copies what it keeps */
    if (!root) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");
        return ESP_FAIL;
    }

    const char *action = cJSON_GetStringValue(cJSON_GetObjectItem(root, "action"));

    if (action && strcmp(action, "spot_alert") == 0) {          /* F02 */
        const char *list = cJSON_GetStringValue(cJSON_GetObjectItem(root, "list"));
        if (list) spot_alert_set(list);
        cJSON_Delete(root);
        char cur[220], body[260];
        spot_alert_get(cur, sizeof cur);           /* callsign characters only */
        snprintf(body, sizeof body, "{\"ok\":true,\"list\":\"%s\"}", cur);
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, body);
    } else if (action && strcmp(action, "wsjtx_udp") == 0) {          /* F01 */
        const char *host = cJSON_GetStringValue(cJSON_GetObjectItem(root, "host"));
        cJSON *port = cJSON_GetObjectItem(root, "port");
        if (!host) {                       /* no host: read back the target */
            char cur[16], body[80];
            int p;
            wsjtx_udp_get(cur, sizeof cur, &p);
            cJSON_Delete(root);
            snprintf(body, sizeof body, "{\"ok\":true,\"host\":\"%s\",\"port\":%d}", cur, p);
            httpd_resp_set_type(req, "application/json");
            return httpd_resp_sendstr(req, body);
        }
        if (!wsjtx_udp_set(host, cJSON_IsNumber(port) ? port->valueint : 2237)) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "host: an IPv4 address or \"\"");
            return ESP_FAIL;
        }
    } else if (action && (strcmp(action, "air_list") == 0 || strcmp(action, "places_list") == 0
                          || strcmp(action, "air_tune") == 0 || strcmp(action, "self_spot") == 0)) {
        /* A self-spot is public and goes out under the operator's callsign, so
         * the TX interlock (when on) applies to posting one. */
        if (strcmp(action, "self_spot") == 0 && cJSON_IsTrue(cJSON_GetObjectItem(root, "post"))
            && !tx_subnet_cmd_ok(req, root, "self spot")) return ESP_OK;
        cJSON *rj = web_activation_cmd(action, root);
        cJSON_Delete(root);
        char *rs = rj ? cJSON_PrintUnformatted(rj) : NULL;
        cJSON_Delete(rj);
        httpd_resp_set_type(req, "application/json");
        esp_err_t e = httpd_resp_sendstr(req, rs ? rs : "{\"ok\":false,\"error\":\"out of memory\"}");
        free(rs);
        return e;
    } else if (action && strcmp(action, "self_spot_test") == 0) {     /* F03 bench hook */
        const char *url = cJSON_GetStringValue(cJSON_GetObjectItem(root, "url"));
        if (!url || !self_spot_set_test_url(url)) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "url: http:// to a private address, or \"\"");
            return ESP_FAIL;
        }
    } else if (action && strcmp(action, "set_freq") == 0) {
        double argv;
        if (!cmd_num_arg(req, root, "hz", &argv)) { cJSON_Delete(root); return ESP_FAIL; }
        {
            /* ⛔ ui_cw_tune_clamp_hz() FIRST - a no-op outside CW mode, but on
             * the CW page this is the ONLY thing standing between a browser
             * tune (spot tap, tap-to-tune, keypad Save - every one of them
             * lands here) and a dial outside the page's CW+Digi range. The
             * Tab5's own equivalent gestures all route through ui_tune_commit()
             * in ui.c; this endpoint never did, which is exactly how a tapped
             * spot could send the RX "far outside the band plan" from the
             * browser (operator, 2026-11-09). */
            uint32_t hz = ui_cw_tune_clamp_hz((uint32_t)argv);
            /* "jump":true - the browser's SPOT PICK, and only that. The Tab5's
             * own spot tap calls ui_note_frequency_jump() before it tunes
             * (spots_lane.c tune_to_spot), so the still display re-frames on
             * the picked station. This endpoint never did: the browser's pick
             * arrived as ordinary tuning, the still display PAGED instead, and
             * the VFO landed at the OPPOSITE edge of the new view (operator,
             * 2026-11-23, web UI edge counter; the Tab5 screen was right).
             * Before the tune - the flag is consumed by the update it causes. */
            {
                const cJSON *jj = cJSON_GetObjectItem(root, "jump");
                if (cJSON_IsTrue(jj)) ui_note_frequency_jump();
            }
            /* FORCED, because every caller of this action is a COMMIT.
             *
             * It used to be the rate-limited cat_set_frequency(), whose return
             * value was discarded - so an entry landing within 200 ms of any
             * other write was dropped in silence. Samuel W7STF: "sometimes when
             * attempting to direct enter from say 7.046MHz, to 3.5MHz, and
             * selecting Save, the frequency entry popup is dismissed, but the
             * VFO and band do not change" (#341). Same class as the mode fix in
             * #340, on the other command.
             *
             * The reason it was left rate-limited was the fear that a drag
             * would stream writes down the CDC pipe. It does not: all five
             * senders in the page are one-shots - the spot tap, the release of
             * a tune drag, the release of a band-plan drag, the DEBOUNCED wheel
             * commit and the keypad Save - and the drag preview is drawn
             * locally with drawBandplan(targetHz) without sending anything.
             * Checked, not assumed.
             *
             * This is what the Tab5 already does for the same gestures:
             * cat_set_frequency_forced() at ui.c's band button and at its own
             * wheel-to-tune, and the header of that function prescribes exactly
             * this use - "deliberate user actions (e.g. preset taps) where the
             * write must go through".
             *
             * rigctld's own F command is deliberately NOT changed with it: a
             * rigctld client is a program, not a finger, and nobody has
             * reported losing a frequency there. */
            cat_set_frequency_forced(hz);
            /* ⭐ TELL THE UI NOW, do not wait to be told (#298 phase 5).
             *
             * This called cat_set_frequency() and stopped, so the Tab5 learned
             * the new dial only from the FA poll - up to 150 ms later. The radio
             * retunes almost at once, so for that window the display mapped a
             * NEW spectrum with the OLD dial, and the trace slid the way the VFO
             * was going and then snapped back. On the bench: "the spectrum and
             * wf wriggle some in the direction of the vfo - then bounce back
             * where it should be", visible on the Tab5 as well as the browser.
             *
             * ⭐ MEASURED before fixing, and the measurement changed the fix.
             * The audio backlog is 0 pairs in 23 of 25 samples with the radio
             * streaming 48,000 pairs/s - so the spectrum is stale by about one
             * FFT window, 21 ms, while our knowledge of the dial was stale by up
             * to 150 ms. The DATA was never the late one. Stamping each spectrum
             * with its capture frequency - the obvious fix, and a big one - would
             * have corrected the smaller of the two lags by a factor of seven.
             *
             * Every other tune path already does this: the band buttons, the
             * memory recall and tap-to-tune all move the display straight after
             * the CAT write. The web path simply never did. */
            ui_update_frequency(hz);
        }
    } else if (action && strcmp(action, "set_pan") == 0) {
        /* ⛔ NOT view_center. That one is the band-plan knob and is ALLOWED to
         * retune; this moves the window inside what the radio already hears and
         * must leave the dial alone. The browser's right-drag used view_center
         * first and the operator caught it immediately: "the Freq changes! This
         * should of course stay put during dragging." */
        double argv;
        if (!cmd_num_arg(req, root, "hz", &argv)) { cJSON_Delete(root); return ESP_FAIL; }
        if (!ui_pan_is_available()) {
            cJSON_Delete(root);
            /* Name the condition rather than answering a bare "no" - with the
             * still view off the spectrum follows the dial and there is no
             * independent window to move. Same rule as T82's refusals. */
            httpd_resp_set_type(req, "application/json");
            httpd_resp_set_status(req, "409 Conflict");
            return httpd_resp_sendstr(req,
                "{\"ok\":false,\"error\":\"still view is off - the spectrum follows the dial, so there is no view to pan\"}");
        }
        /* QUEUED, never applied here - see ui_request_pan_hz(). */
        ui_request_pan_hz((int64_t)argv);
    } else if (action && strcmp(action, "view_center") == 0) {
        /* The band-plan knob, from the browser. Deliberately NOT set_freq: the
         * gesture moves the WINDOW and must be allowed to leave the dial alone,
         * which a frequency write cannot express. Same entry point the Tab5's
         * own strip uses, so the two screens cannot drift. */
        double argv;
        if (!cmd_num_arg(req, root, "hz", &argv)) { cJSON_Delete(root); return ESP_FAIL; }
        /* QUEUED, never applied here - see ui_request_bandplan_view(). */
        ui_request_bandplan_view((int64_t)argv);
    } else if (action && strcmp(action, "set_band") == 0) {
        if (wspr_owns_the_dial(req, root, "Band")) return ESP_OK;
        double argv;
        if (!cmd_num_arg(req, root, "hz", &argv)) { cJSON_Delete(root); return ESP_FAIL; }
        {
            uint32_t center_hz = (uint32_t)argv;
            uint32_t target    = ui_band_last_hz(center_hz);
            // Same rule as the Tab5's own band buttons: a band change stands
            // auto-answer down, because the antenna is probably not tuned for
            // the new band. Doing it from the browser must not be the loophole.
            ft8_band_change_stand_down("band changed");
            // Same clamp as set_freq above - a no-op outside CW mode, but a
            // band preset recalled while on the CW page must land inside its
            // CW+Digi range exactly like every other tune on this page.
            uint32_t want = ui_cw_tune_clamp_hz(target ? target : center_hz);
            /* RTTY page: the middle of the band's DiGi segment, exactly as
             * the Tab5's band popup does - one function, both paths. */
            want = ui_band_change_target_hz(center_hz, want);
            /* Forced, exactly as the Tab5's own band button does (ui.c
             * band_preset_cb). A band change is a deliberate one-shot, and the
             * plain call is droppable: tune, then change band within 200 ms,
             * and the band change is discarded while the display has already
             * been moved to it optimistically below - which reads as "I
             * selected 80 m and it put me back where I was" (Samuel W7STF). */
            cat_set_frequency_forced(want);
            /* Same reason as set_freq above: the Tab5's own band buttons move
             * the display immediately (ui.c band_preset_cb) and this path did
             * not, so a band change from the browser left the Tab5 mapping a
             * whole new band's spectrum with the old dial until the FA poll
             * caught up. */
            ui_update_frequency(want);
            /* T188: and the mode last used on that band, exactly as the Tab5's
             * own band button does. */
            ui_band_recall_mode(center_hz, want);
        }
    } else if (action && strcmp(action, "set_mode") == 0) {
        if (wspr_owns_the_dial(req, root, "Mode")) return ESP_OK;
        const char *mode = cJSON_GetStringValue(cJSON_GetObjectItem(root, "mode"));
        /* ⛔ cat_request_mode(), NOT cat_set_mode(). This was the direct
         * call, whose return value was discarded - and cat_set_mode() SHARES
         * THE 200 ms RATE LIMIT with cat_set_frequency() and returns
         * ESP_ERR_TIMEOUT when it loses. The page clicks a spot with
         *
         *     sendCmd({action:"set_freq", ...});
         *     sendCmd({action:"set_mode", ...});
         *
         * back to back, so the frequency took the budget and the mode was
         * dropped on the floor, silently, every time. Reported as "it is not
         * changing mode after the spot type" (operator) and, decisively, by
         * Samuel W7STF as an ASYMMETRY: "selecting the change via the Tab5, the
         * change is honored properly" - because every Tab5 path already goes
         * through the poll task (spots_lane.c, memory_modal.c, tune_modal.c,
         * ui.c) and only the browser did not.
         *
         * This is the same bug the FT8-entry and memory-recall paths had in
         * v0.18.6, fixed there the same way and recorded in ui.c:2058 as "the
         * radio stayed in the previous mode. cat_request_mode is retried". */
        if (mode) cat_request_mode(mode);
    } else if (action && strcmp(action, "server_mode") == 0) {
        /* T19. {"action":"server_mode","on":true} - stop drawing, keep the
         * WebSocket fed. Omit "on" to toggle. RAM only; see ui.h. */
        cJSON *jo = cJSON_GetObjectItem(root, "on");
        ui_set_server_mode(cJSON_IsBool(jo) ? cJSON_IsTrue(jo)
                                            : !ui_get_server_mode());
        cJSON_Delete(root);
        char body[48];
        snprintf(body, sizeof(body), "{\"ok\":true,\"server_mode\":%s}",
                 ui_get_server_mode() ? "true" : "false");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "cw_tune") == 0) {
        /* CW-Tune (A4 step 2): put the dial on the CW signal nearest to it.
         * One shot per call - see the note in ui.h for why nothing here runs
         * on its own. RX only; it cannot key the radio.
         *
         * ⭐ ONE ACTION, TWO ESTIMATORS, EXACTLY AS THE TAB5 GESTURE DOES IT.
         * The Tab5's long press on the BW label (bw_label_long_cb) means "put
         * the dial on the signal": a zero-beat in CW, T90's filter-edge snap
         * in USB/LSB. This endpoint only ever ran the CW half, so a web
         * operator in SSB got "not in CW/CW-R" and the SSB estimator had no
         * remote caller at all. Ralph DL1HR asked for the gesture on the web;
         * half of it would have been the wrong thing to give him.
         *
         * ⛔ THE DISPATCH IS THE CW ESTIMATOR'S OWN REFUSAL, not a mode read
         * here - the same rule bw_label_long_cb records. Reading the mode in
         * this file would be a third model that can disagree with both.
         *
         * ⚠ The SSB half is ASYNCHRONOUS: ui_sb_tune_start() opens a 4 s vote
         * window and sb_tune_tick() moves the dial (or not) when it closes.
         * LISTENING is therefore a success, not an error - the page says so
         * and the dial speaks for itself. CW's own LISTENING (up to 8 s) is
         * the same thing for the same reason. */
        int32_t moved = 0;
        ui_cw_tune_t r = ui_cw_tune_to_peak(&moved);
        cJSON_Delete(root);
        char body[160];
        if (r == UI_CW_TUNE_OK)
            snprintf(body, sizeof(body),
                     "{\"ok\":true,\"mode\":\"cw\",\"moved_hz\":%d}", (int)moved);
        else if (r == UI_CW_TUNE_LISTENING)
            snprintf(body, sizeof(body),
                     "{\"ok\":true,\"mode\":\"cw\",\"listening\":true,"
                     "\"note\":\"listening for up to 8 s\"}");
        else if (r != UI_CW_TUNE_NOT_CW)
            snprintf(body, sizeof(body),
                     "{\"ok\":false,\"mode\":\"cw\",\"error\":\"%s\"}",
                     ui_cw_tune_reason(r));
        else {
            ui_sb_tune_t sb = ui_sb_tune_start();
            if (sb == UI_SB_TUNE_LISTENING)
                snprintf(body, sizeof(body),
                         "{\"ok\":true,\"mode\":\"ssb\",\"listening\":true,"
                         "\"note\":\"listening for 4 s\"}");
            else if (sb == UI_SB_TUNE_OK)
                snprintf(body, sizeof(body), "{\"ok\":true,\"mode\":\"ssb\"}");
            else
                snprintf(body, sizeof(body),
                         "{\"ok\":false,\"mode\":\"ssb\",\"error\":\"%s\"}",
                         ui_sb_tune_reason(sb));
        }
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "rit_park") == 0) {
        /* Park an engaged RIT offset, or put the parked one back - the Tab5's
         * long press on the RIT pill, which a browser has no way to perform.
         * Roy KI0ER's round robin: one station off frequency, the offset
         * wanted and unwanted as the turn passes round, and clearing it is a
         * different intention that loses the value.
         *
         * ⛔ ONE implementation, in ui.c. This used to live only inside the
         * LVGL callback; it was moved out rather than copied, so the parked
         * value is one static int that both surfaces move. A second copy here
         * would park on the web and restore nothing on the glass. */
        int hz = 0;
        ui_rit_park_t r = ui_rit_park_toggle(&hz);
        cJSON_Delete(root);
        char body[96];
        if (r == UI_RIT_NOTHING)
            snprintf(body, sizeof(body),
                     "{\"ok\":false,\"error\":\"No RIT offset to restore\"}");
        else
            snprintf(body, sizeof(body), "{\"ok\":true,\"%s\":true,\"hz\":%d}",
                     (r == UI_RIT_PARKED) ? "parked" : "restored", hz);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "out_power") == 0) {
        /* ⭐ OUTPUT POWER ON THE WEB (Ralph DL1HR's gap class). The Tab5 has
         * had a per-band Output power slider since 2026-09-15; the browser had
         * nothing at any layer - not an action, not a setting, not a status
         * field.
         *
         * ⛔ IT IS A LADDER, NOT A NUMBER, and that is why it is an action
         * rather than a settings key. The achievable levels come from THIS
         * band’s power calibration sweep (power_cal_list_watts), and each watt
         * figure is paired with the lowest PA voltage that produced it. A
         * browser allowed to post a bare wattage would be asking for a power
         * the PA may never have made - the "nearby-voltage guess"
         * power_cal_modal.c already refuses to give. So: no argument lists the
         * ladder, and a watts_x100 that is not ON the ladder is refused by
         * name rather than rounded to a neighbour.
         *
         * ⛔ AND IT MUST NOT WRITE THE PA MID-BURST OR UNDER WSPR. Both guards
         * are the Tab5’s, for the reasons written at its slider:
         * wspr_rx_owns_pa() (NOT wspr_rx_running() - John W5JSS, 2026-10-18,
         * whose receiver failed to start while the page still owned the
         * register), and a TX in progress. The per-band TARGET is still stored
         * when the radio is busy; only the voltage write waits. */
        const char *band = adif_log_band_for_freq(cat_get_frequency());
        uint16_t w_x100[PWRCAL_STEPS], v_x10[PWRCAL_STEPS];
        int n = (band && band[0])
                ? power_cal_list_watts(band, w_x100, v_x10, PWRCAL_STEPS) : 0;

        cJSON *jw = cJSON_GetObjectItem(root, "watts_x100");
        if (!cJSON_IsNumber(jw)) {
            /* No argument: report the ladder and where we are on it. */
            cJSON_Delete(root);
            cJSON *out = cJSON_CreateObject();
            cJSON_AddBoolToObject(out, "ok", true);
            cJSON_AddStringToObject(out, "band", (band && band[0]) ? band : "");
            cJSON_AddBoolToObject(out, "calibrated", n > 0);
            cJSON *arr = cJSON_AddArrayToObject(out, "watts_x100");
            for (int i = 0; i < n; i++)
                cJSON_AddItemToArray(arr, cJSON_CreateNumber(w_x100[i]));
            uint16_t cur = 0;
            if (band && band[0] && settings_get_pwr_target_watts(band, &cur))
                cJSON_AddNumberToObject(out, "target_x100", cur);
            cJSON_AddBoolToObject(out, "busy",
                                  ft8_tx_get_status(NULL, 0, NULL) != FT8_TX_IDLE ||
                                  wspr_tx_get_status(NULL, 0, NULL) != WSPR_TX_IDLE);
            cJSON_AddBoolToObject(out, "wspr_owns_pa", wspr_rx_owns_pa());
            char *txt = cJSON_PrintUnformatted(out);
            cJSON_Delete(out);
            httpd_resp_set_type(req, "application/json");
            httpd_resp_sendstr(req, txt ? txt : "{\"ok\":false}");
            if (txt) free(txt);
            return ESP_OK;
        }

        uint16_t want = (uint16_t)jw->valuedouble;
        cJSON_Delete(root);
        char body[176];
        int idx = -1;
        for (int i = 0; i < n; i++) if (w_x100[i] == want) { idx = i; break; }
        if (n == 0)
            snprintf(body, sizeof(body),
                     "{\"ok\":false,\"error\":\"%s is not power-calibrated\"}",
                     (band && band[0]) ? band : "this band");
        else if (idx < 0)
            snprintf(body, sizeof(body),
                     "{\"ok\":false,\"error\":\"%u.%02u W is not a calibrated level on %s\"}",
                     (unsigned)(want / 100), (unsigned)(want % 100), band);
        else {
            settings_set_pwr_target_watts(band, w_x100[idx]);
            bool busy = ft8_tx_get_status(NULL, 0, NULL) != FT8_TX_IDLE ||
                        wspr_tx_get_status(NULL, 0, NULL) != WSPR_TX_IDLE;
            bool wspr = wspr_rx_owns_pa();
            if (!busy && !wspr) {
                cat_request_pa_voltage_x10(v_x10[idx]);
                snprintf(body, sizeof(body),
                         "{\"ok\":true,\"watts_x100\":%u,\"pa_v_x10\":%u}",
                         (unsigned)w_x100[idx], (unsigned)v_x10[idx]);
            } else {
                /* Stored, not applied - and said so, because a control that
                 * silently does half of what it says is the worse failure. */
                snprintf(body, sizeof(body),
                         "{\"ok\":true,\"watts_x100\":%u,\"deferred\":true,"
                         "\"note\":\"stored; the PA is %s\"}",
                         (unsigned)w_x100[idx], wspr ? "held by WSPR" : "transmitting");
            }
            ESP_LOGI(TAG, "web: output power on %s -> %u.%02u W%s", band,
                     (unsigned)(w_x100[idx] / 100), (unsigned)(w_x100[idx] % 100),
                     (!busy && !wspr) ? "" : " (stored, not applied)");
        }
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "set_bw") == 0) {
        if (wspr_owns_the_dial(req, root, "BW")) return ESP_OK;
        double argv;
        if (!cmd_num_arg(req, root, "hz", &argv)) { cJSON_Delete(root); return ESP_FAIL; }
        {
            uint32_t bw = (uint32_t)argv;
            /* ⛔ AM IS OUR FILTER, NOT THE RADIO'S - nothing is written
             * to the QMX here. Its AM bandwidth is fixed and is not in
             * the I/Q path at all. Decided on the DEVICE rather than by
             * the caller, so the browser, the glass and the drawer
             * cannot disagree about what "set the bandwidth" means in
             * AM; the browser used to be told "CW / SSB only" and had
             * no way to set it at all.
             *
             * The list is RF widths, so halve it for the half-bandwidth
             * the demodulator works in. The same two writes as ui.c's
             * bw_preset_cb, which is what already works on the glass. */
            if (strstr(ui_get_mode_str(), "AM")) {
                int half = (int)bw / 2;
                rx_audio_set_am_half_bw_hz(half);
                settings_set_rxaud_am_half_bw_h100((uint8_t)(half / 100));
                ESP_LOGI(TAG, "web: AM filter -> %u Hz RF (half %d)",
                         (unsigned)bw, half);
            } else if (bw >= 1000) {
                cat_request_ssb_bandwidth(bw);  // SSB: three-write recipe via poll task
            } else {
                cat_request_cw_passband(bw);    // CW: MMCW menu item (Kenwood FW is rejected)
            }
        }
    } else if (action && strcmp(action, "still_view") == 0) {
        /* Was a bench-only control while #298 was being judged. It is a real
         * setting now (drawer + web Settings), so this PERSISTS - a dev action
         * that silently reverts on the next boot is worse than none. */
        cJSON *on = cJSON_GetObjectItem(root, "on");
        bool v = cJSON_IsBool(on) ? cJSON_IsTrue(on) : true;
        ui_set_still_view(v);
        settings_set_still_view(v);
        ESP_LOGI(TAG, "web: still display -> %s", v ? "on" : "off");
    } else if (action && strcmp(action, "set_zoom") == 0) {
        if (wspr_owns_the_dial(req, root, "Zoom")) return ESP_OK;
        double argv;
        if (!cmd_num_arg(req, root, "zoom", &argv)) { cJSON_Delete(root); return ESP_FAIL; }
        /* Queued for the LVGL task, never applied here: a display_lock(50)
         * here dropped most requests without a word - see ui_request_zoom(). */
        ui_request_zoom((float)argv);
    } else if (action && strcmp(action, "set_rit") == 0) {
        // RIT offset in Hz; 0 clears it and switches RIT off at the radio. Same
        // entry point the Tab5's tap-to-RIT uses, so the write goes through the
        // poll task with the mandatory RC; in front of it (see cat.c), and both
        // screens then show the one offset that is actually set.
        //
        // No "arm" here on purpose: arming is a property of the input surface, and
        // the browser owns its own. cat_request_rit_hz() clamps to CAT_RIT_MAX_HZ.
        double argv;
        if (!cmd_num_arg(req, root, "hz", &argv)) { cJSON_Delete(root); return ESP_FAIL; }
        cat_request_rit_hz((int)argv);
        ESP_LOGI(TAG, "web: RIT -> %+d Hz", (int)argv);
#if ADIF_BENCH_FILL
    /* ⛔ BENCH ONLY - compiled out of every release (ADIF_BENCH_FILL is 0 in
     * adif_log.h). Fills SPIFFS with /spiffs/fill.bin so the full-partition
     * QSO path can be tested on hardware without touching qso.adi, then
     * removes it. {"action":"spiffs_fill","kb":N} appends up to N KB until
     * SPIFFS refuses; {"action":"spiffs_unfill"} deletes the file. */
    } else if (action && strcmp(action, "spiffs_fill") == 0) {
        cJSON *jkb = cJSON_GetObjectItem(root, "kb");
        int kb = cJSON_IsNumber(jkb) ? (int)jkb->valuedouble : 1024;
        if (kb <= 0 || kb > 1024) kb = 1024;
        static char blk[1024];
        memset(blk, 'F', sizeof blk);
        int done = 0;
        spiffs_guard_take();
        FILE *ff = fopen("/spiffs/fill.bin", "a");
        if (ff) {
            for (; done < kb; done++) {
                if (fwrite(blk, 1, sizeof blk, ff) != sizeof blk) break;
                if (fflush(ff) != 0 || fsync(fileno(ff)) != 0) break;
            }
            fclose(ff);
        }
        spiffs_guard_give();
        size_t tot = 0, used = 0;
        esp_spiffs_info("storage", &tot, &used);
        ESP_LOGW(TAG, "BENCH spiffs_fill: wrote %d of %d KB; storage %u/%u KB used",
                 done, kb, (unsigned)(used / 1024), (unsigned)(tot / 1024));
    } else if (action && strcmp(action, "spiffs_unfill") == 0) {
        spiffs_guard_take();
        int r = remove("/spiffs/fill.bin");
        esp_spiffs_gc("storage", 65536);
        spiffs_guard_give();
        ESP_LOGW(TAG, "BENCH spiffs_unfill: remove=%d", r);
#endif
    } else if (action && strcmp(action, "log_qso") == 0) {
        /* ⭐ MANUAL CW/SSB LOGGING FROM THE BROWSER (T108 parity). The Tab5 got
         * this first; Randy N4OPI works from the web, and a feature that exists
         * on one surface only is the gap class this project keeps re-finding.
         *
         * ⛔ THE SAME THREE FIELDS AND NO MORE. Everything else - date, time,
         * frequency, band, mode, our callsign, our grid, the activation - is
         * read from the device here exactly as manual_log_modal.c reads it, so
         * a QSO logged from the browser is indistinguishable from one logged on
         * the glass. The browser is NOT allowed to supply them: a page with a
         * stale frequency would write a record on the wrong band. */
        const char *call = cJSON_GetStringValue(cJSON_GetObjectItem(root, "call"));
        const char *rs   = cJSON_GetStringValue(cJSON_GetObjectItem(root, "rst_sent"));
        const char *rr   = cJSON_GetStringValue(cJSON_GetObjectItem(root, "rst_rcvd"));
        /* Name, QTH and a remark - what the operator was told on the air and
         * the device cannot know (Gyula HA3HZ, 2026-11-10). Optional. This is
         * NOT an exception to the rule above: frequency, mode and time still
         * come from the device only. */
        char nm[ADIF_NAME_MAX], qt[ADIF_QTH_MAX], cm[ADIF_COMMENT_MAX];
        log_free_text(nm, sizeof nm, cJSON_GetStringValue(cJSON_GetObjectItem(root, "name")));
        log_free_text(qt, sizeof qt, cJSON_GetStringValue(cJSON_GetObjectItem(root, "qth")));
        log_free_text(cm, sizeof cm, cJSON_GetStringValue(cJSON_GetObjectItem(root, "comment")));
        char ucall[32] = "";
        if (call) {
            size_t n = 0;
            while (*call == ' ') call++;
            while (*call && n + 1 < sizeof(ucall)) {
                char c = *call++;
                ucall[n++] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
            }
            while (n > 0 && ucall[n - 1] == ' ') n--;
            ucall[n] = '\0';
        }
        const char *mode = manual_log_mode();   /* the Tab5's own rule */
        const char *err = NULL;
        if (!ucall[0])            err = "Enter a callsign";
        else if (!mode[0])        err = manual_log_no_mode_reason();

        if (!err) {
            SETTINGS_ON_HEAP(cfg);
            settings_load_all(cfg);
            char om[24];
            adif_qso_t qso = {
                .their_call = ucall,
                .my_call    = cfg->my_callsign,
                .my_grid    = cfg->my_grid,
                .freq_hz    = ui_get_dial_freq_hz(),
                .mode       = mode,
                .submode    = strcmp(mode, "OLIVIA") == 0 ? olivia_mode_submode(om, sizeof om) : NULL,
                .rst_sent   = (rs && rs[0]) ? rs : NULL,
                .rst_rcvd   = (rr && rr[0]) ? rr : NULL,
                .qso_time   = time(NULL),
                .name       = nm,
                .qth        = qt,
                .comment    = cm,
            };
            // The answer must say what happened: a refused QSO answered
            // {"ok":true} until 2026-11-13 (found by the bench test of the
            // full-storage path), so the web log form reported it as logged.
            if (adif_log_record(&qso))
                ESP_LOGI(TAG, "web: logged %s %s at %lu Hz", ucall, mode,
                         (unsigned long)qso.freq_hz);
            else
                err = "NOT logged - log storage full: download the log, then clear it";
        }
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        if (err) {
            httpd_resp_set_status(req, "400 Bad Request");
            char msg[96];
            snprintf(msg, sizeof msg, "{\"ok\":false,\"error\":\"%s\"}", err);
            return httpd_resp_sendstr(req, msg);
        }
        /* Answer with what the activation count now is, so the page can say
         * "7/10" without a second round trip. */
        {
            char ref[24];
            int n = 0, need = settings_activation_target();
            if (settings_get_activation_ref(ref, sizeof(ref)))
                n = adif_log_count_activation(ref);
            char msg[160];
            snprintf(msg, sizeof msg,
                     "{\"ok\":true,\"call\":\"%s\",\"act_qsos\":%d,\"act_need\":%d,\"total\":%d}",
                     ucall, n, need, adif_log_count());
            return httpd_resp_sendstr(req, msg);
        }
    } else if (action && strcmp(action, "set_activation") == 0) {
        // Start or stop an activation. type 0 stops; 1..N-1 are the programmes
        // in settings.c's k_act[] (POTA, SOTA, WWFF, IOTA, GMA, WCA, WWBOTA)
        // with a reference. Mirrors activation_modal.c's go button, including its
        // refusals: a reference is required to start, and settings_set_activation()
        // is the thing that decides whether one is usable (it trims), so the answer
        // is read back from it rather than guessed here.
        cJSON *jt = cJSON_GetObjectItem(root, "type");
        const char *ref = cJSON_GetStringValue(cJSON_GetObjectItem(root, "ref"));
        int t = cJSON_IsNumber(jt) ? (int)jt->valuedouble : -1;
        const char *err = NULL;
        if (t == 0) {
            /* ⛔ activation_stop(), NOT settings_set_activation(0): the
             * per-activation ADIF export lived in the Tab5 button handler,
             * so stopping from here silently skipped the file. One stop,
             * both surfaces. */
            char note[160];
            activation_stop(note, sizeof(note));
            ESP_LOGI(TAG, "web: %s", note);
        } else if (t > 0 && t < (int)settings_activation_type_count()) {
            /* ⛔ ANY PROGRAMME IN THE TABLE. This was `t == 1 || t == 2`,
             * so the five added in T115 were answered "Unknown activation
             * type" from a picker that offered them. */
            if (!ref || !ref[0]) {
                err = "Enter the park or summit reference first";
            } else {
                const char *sig = cJSON_GetStringValue(cJSON_GetObjectItem(root, "sig"));
                if (t == SETTINGS_ACT_OTHER && sig) settings_set_activation_sig(sig);
                settings_set_activation((uint8_t)t, ref);
                if (settings_get_activation_type() == 0) err = "That reference is not usable";
                else ESP_LOGI(TAG, "web: activation started: %s %s",
                              settings_activation_sig_name_for((uint8_t)t), ref);
            }
        } else {
            err = "Unknown activation type";
        }
        if (err) {
            cJSON_Delete(root);
            httpd_resp_set_type(req, "application/json");
            httpd_resp_set_status(req, "400 Bad Request");
            char msg[96];
            snprintf(msg, sizeof msg, "{\"ok\":false,\"error\":\"%s\"}", err);
            httpd_resp_sendstr(req, msg);
            return ESP_OK;
        }
    } else if (action && strcmp(action, "hop") == 0) {
        /* Hold band / Resume / Next band, the Tab5's two buttons.
         *   {"action":"hop","page":"ft8"|"wspr","op":"hold"|"resume"|"next"}
         * Only while hopping is on. Keys nothing. */
        const char *page = cJSON_GetStringValue(cJSON_GetObjectItem(root, "page"));
        const char *op   = cJSON_GetStringValue(cJSON_GetObjectItem(root, "op"));
        const bool wspr = page && strcmp(page, "wspr") == 0;
        const char *err = NULL;
        bool on = false;
        if (wspr) {
            on = wspr_screen_view_hop_state(NULL, NULL);
        } else if (page && strcmp(page, "ft8") == 0) {
            ft8_hop_state_t hs;
            ft8_hop_get_state(&hs);
            on = hs.hopping;
        }
        if (!on) err = "band hopping is not on";
        else if (op && strcmp(op, "next") == 0) {
            if (wspr) wspr_screen_view_hop_request_next(); else ft8_hop_request_next();
        } else if (op && (strcmp(op, "hold") == 0 || strcmp(op, "resume") == 0)) {
            const bool hold = op[0] == 'h';
            if (wspr) wspr_screen_view_hop_set_hold(hold); else ft8_hop_set_hold(hold);
        } else err = "op must be hold, resume or next";
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        char msg[96];
        if (err) snprintf(msg, sizeof msg, "{\"ok\":false,\"error\":\"%s\"}", err);
        else     snprintf(msg, sizeof msg, "{\"ok\":true}");
        httpd_resp_sendstr(req, msg);
        return ESP_OK;
    } else if (action && strcmp(action, "set_ft8_mode") == 0) {
        // #221: switch FT8/FT4 from the API. This is not merely a setting - the
        // Tab5's own preset also retunes the radio, clears stale decodes and
        // repaints labels - so it is deferred to the LVGL task exactly like
        // cq_start. Until this existed the only way to reach FT4 was a finger on
        // the Preset button, which made every FT4 test need the operator.
        //   {"action":"set_ft8_mode","mode":"ft4"}                 keep frequency
        //   {"action":"set_ft8_mode","mode":"ft8","freq_hz":14074000}
        //   {"action":"set_ft8_mode","mode":"js8"}                 keep frequency
        const char *m  = cJSON_GetStringValue(cJSON_GetObjectItem(root, "mode"));
        cJSON      *fz = cJSON_GetObjectItem(root, "freq_hz");
        ft8_op_mode_t mode = FT8_OP_MODE_FT8;
        bool ok = false;
        if (m && strcasecmp(m, "ft8") == 0)      { mode = FT8_OP_MODE_FT8; ok = true; }
        else if (m && strcasecmp(m, "ft4") == 0) { mode = FT8_OP_MODE_FT4; ok = true; }
        else if (m && strcasecmp(m, "js8") == 0) {
            /* Refused HERE as well as in ft8_op_mode_set(), so the caller gets
             * a reason instead of {"ok":true} followed by nothing happening. */
            ok = ftx_protocol_is_implemented(FTX_PROTOCOL_JS8);
            mode = FT8_OP_MODE_JS8;
            if (!ok) {
                cJSON_Delete(root);
                httpd_resp_set_type(req, "application/json");
                httpd_resp_sendstr(req,
                    "{\"ok\":false,\"error\":\"JS8 is not implemented in this build\"}");
                return ESP_OK;
            }
        }
        if (ok) {
            ft8_screen_view_request_preset(
                cJSON_IsNumber(fz) ? (uint32_t)fz->valuedouble : 0, mode);
        }
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, ok ? "{\"ok\":true}"
                                   : "{\"ok\":false,\"error\":\"mode must be ft8, ft4 or js8\"}");
        return ESP_OK;
    } else if (action && strcmp(action, "js8_text_plan") == 0) {
        /* What a message would COST, without transmitting any of it. The
         * operator agrees to the air time before the radio is keyed, not
         * after - a 3-frame message is 45 seconds of holding a frequency.
         *   {"action":"js8_text_plan","text":"..."} */
        const char *txt = cJSON_GetStringValue(cJSON_GetObjectItem(root, "text"));
        int frames = 0, secs = 0;
        char norm[256];
        bool ok = js8_ftx_plan(txt ? txt : "", &frames, &secs, norm, sizeof(norm));
        cJSON_Delete(root);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddBoolToObject(o, "ok", ok);
        cJSON_AddNumberToObject(o, "frames", frames);
        cJSON_AddNumberToObject(o, "secs", secs);
        /* The NORMALISED text, deliberately: upper-cased, whitespace
         * collapsed, unsendable characters dropped. What will go out is not
         * always what was typed, and the operator should see which. */
        cJSON_AddStringToObject(o, "text", norm);
        char *js = cJSON_PrintUnformatted(o);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, js ? js : "{\"ok\":false}");
        cJSON_free(js);
        cJSON_Delete(o);
        return ESP_OK;
    } else if (action && strcmp(action, "touch") == 0) {
        /* A finger on the Tab5 glass. {"x":640,"y":360} taps; "ms" holds;
         * "x2","y2" drag there; "b":{...the same...} is a second finger.
         * Screen coordinates, as in /ss.bmp. A tap can press any button,
         * including one that transmits, so the TX interlock applies. */
        if (!tx_subnet_cmd_ok(req, root, "screen touch")) return ESP_OK;
        vt_finger_t f[2];
        int fingers = 0;
        cJSON *src[2] = { root, cJSON_GetObjectItem(root, "b") };
        for (int i = 0; i < 2 && cJSON_IsObject(src[i]); i++) {
            cJSON *x = cJSON_GetObjectItem(src[i], "x"), *y = cJSON_GetObjectItem(src[i], "y");
            if (!cJSON_IsNumber(x) || !cJSON_IsNumber(y)) break;
            cJSON *x2 = cJSON_GetObjectItem(src[i], "x2"), *y2 = cJSON_GetObjectItem(src[i], "y2");
            int v[4] = { x->valueint, y->valueint,
                         cJSON_IsNumber(x2) ? x2->valueint : x->valueint,
                         cJSON_IsNumber(y2) ? y2->valueint : y->valueint };
            for (int k = 0; k < 4; k++) {
                int max = (k & 1) ? 719 : 1279;
                v[k] = v[k] < 0 ? 0 : v[k] > max ? max : v[k];
            }
            f[fingers++] = (vt_finger_t){ v[0], v[1], v[2], v[3] };
        }
        cJSON *ms = cJSON_GetObjectItem(root, "ms");
        if (!fingers || !virtual_touch_start(f, fingers, cJSON_IsNumber(ms) ? ms->valueint : 120)) {
            cJSON_Delete(root);
            httpd_resp_set_status(req, fingers ? "409 Conflict" : "400 Bad Request");
            httpd_resp_sendstr(req, fingers ? "{\"ok\":false,\"err\":\"a touch is still running\"}"
                                            : "{\"ok\":false,\"err\":\"x and y needed\"}");
            return ESP_OK;
        }
    } else if (action && strcmp(action, "js8_text") == 0) {
        /* Transmit free text. Deferred to the LVGL task exactly like cq_start
         * - js8_ftx_start() encodes and arms, and ft8_tx_arm() blocks briefly,
         * so neither may run here. The outcome returns via /api/status. */
        if (!tx_subnet_cmd_ok(req, root, "JS8 free text")) return ESP_OK;
        const char *txt = cJSON_GetStringValue(cJSON_GetObjectItem(root, "text"));
        if (!txt || !txt[0]) {
            cJSON_Delete(root);
            httpd_resp_set_status(req, "400 Bad Request");
            httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"no text\"}");
            return ESP_OK;
        }
        ft8_screen_view_request_freetext(txt);
    } else if (action && strcmp(action, "cw_send") == 0) {
        /* T159 (Ralph DL1HR): send CW text from the browser - a macro (with its
         * placeholders still in it) or free text. Deferred to the LVGL task for
         * the same reason as js8_text above: expansion, the sim interlock and
         * the CAT hand-off all belong to cw_screen_view.c's single send path,
         * none of it safe to run on this task. Only takes effect while the
         * Tab5 is actually on the CW page (its own 500 ms timer drains the
         * request) - switch it there first with set_screen. */
        if (!tx_subnet_cmd_ok(req, root, "CW send")) return ESP_OK;
        const char *txt = cJSON_GetStringValue(cJSON_GetObjectItem(root, "text"));
        if (!txt || !txt[0]) {
            cJSON_Delete(root);
            httpd_resp_set_status(req, "400 Bad Request");
            httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"no text\"}");
            return ESP_OK;
        }
        /* APPENDS since 2026-11-10 (type-ahead): the page sends each word as
         * it is completed. A full buffer is said, not swallowed. */
        if (!cw_screen_view_request_send(txt)) {
            cJSON_Delete(root);
            httpd_resp_set_status(req, "409 Conflict");
            httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"CW queue full\"}");
            return ESP_OK;
        }
    } else if (action && strcmp(action, "cw_adopt") == 0) {
        /* Set or clear the CW page's station from the browser - the web half
         * of T162's "tap to enter a callsign" (Gyula HA3HZ, 2026-11-10). An
         * empty call clears it, which is what a tap on the adopted card does.
         * Safe from this task: adopt and reset only swap strings under the
         * spinlock, and the Tab5's card repaints from its own 500 ms tick.
         * Letters, digits and '/' only - it is keyed as {CALL} and written to
         * the log as CALL. */
        const char *call = cJSON_GetStringValue(cJSON_GetObjectItem(root, "call"));
        char c2[16] = ""; size_t n = 0; bool bad = false;
        for (const char *p = call ? call : ""; *p; p++) {
            char c = *p;
            if (c == ' ') continue;
            if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/') ||
                n + 1 >= sizeof(c2)) { bad = true; break; }
            c2[n++] = c;
        }
        c2[n] = '\0';
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        if (bad) {
            httpd_resp_set_status(req, "400 Bad Request");
            return httpd_resp_sendstr(req,
                "{\"ok\":false,\"error\":\"A callsign is letters, digits and / only, 15 at most\"}");
        }
        if (c2[0]) cw_qso_adopt(c2); else cw_qso_reset();
        char body[64];
        snprintf(body, sizeof body, "{\"ok\":true,\"target\":\"%s\"}", c2);
        return httpd_resp_sendstr(req, body);
    } else if (action && strcmp(action, "cw_cancel") == 0) {
        /* T145 / type-ahead: drop everything not yet keyed. Cannot stop what
         * the radio already holds - KY has no abort (measured 2026-11-02).
         * Safe from any task: it only clears two queues. */
        int dropped = cw_screen_view_cancel_send();
        cJSON_Delete(root);
        char body[64];
        snprintf(body, sizeof body, "{\"ok\":true,\"dropped\":%d}", dropped);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "cw_macro_edit") == 0) {
        /* T159 follow-up (Ralph DL1HR): edit one of the six macros from the
         * browser. A plain settings write - not deferred to the LVGL task like
         * cw_send above, because settings_set_cw_msg_for_set() only touches
         * the settings store (mutex-protected, any task), never LVGL objects.
         * Writes the slot of whichever set is CURRENTLY ACTIVE
         * (qmx_settings_t.cw_msg_set) - same set the six web buttons are
         * already showing, so there is no separate "which set" to get wrong. */
        cJSON *ji = cJSON_GetObjectItem(root, "idx");
        const char *mtxt = cJSON_GetStringValue(cJSON_GetObjectItem(root, "text"));
        if (!cJSON_IsNumber(ji) || ji->valueint < 0 || ji->valueint > 5 || !mtxt) {
            cJSON_Delete(root);
            httpd_resp_set_status(req, "400 Bad Request");
            httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"need idx 0-5 and text\"}");
            return ESP_OK;
        }
        SETTINGS_ON_HEAP(mcws);
        settings_load_all(mcws);
        settings_set_cw_msg_for_set(mcws->cw_msg_set, (uint8_t)ji->valueint, mtxt);
    } else if (action && strcmp(action, "js8_text_cancel") == 0) {
        /* ⛔ Reachable while transmitting, on purpose. A run holds the
         * frequency for up to three minutes and the operator must be able to
         * stop it from wherever they are. */
        js8_ftx_cancel();
    } else if (action && strcmp(action, "cq_start") == 0) {
        // Restart a CQ run from the browser (Dennis WN4FLA): a CQ that has timed out
        // or hit its call limit otherwise needs a walk back to the Tab5. Deferred to
        // the LVGL task inside ft8_screen_view - do NOT call the QSO machine from
        // this HTTP task.
        if (!tx_subnet_cmd_ok(req, root, "CQ run")) return ESP_OK;
        ft8_screen_view_request_cq();
    } else if (action && strcmp(action, "cq_parity") == 0) {
        // Randy N4OPI: choose the CQ slot window from the browser. -1 any,
        // 0 EVEN, 1 ODD - the same three the Tab5's TXCQ button cycles, and
        // the same single piece of state, so the two surfaces cannot drift.
        cJSON *v = cJSON_GetObjectItem(root, "value");
        ft8_screen_view_set_cq_parity(cJSON_IsNumber(v) ? v->valueint : -1);
    } else if (action && strcmp(action, "set_screen") == 0) {
        // Switch the Tab5 between the panadapter and FT8/FT4 from the browser.
        // Deferred to the LVGL task (see ui_request_base_mode) - the switch
        // spawns/stops ft8_task and moves widgets.
        const char *scr = cJSON_GetStringValue(cJSON_GetObjectItem(root, "screen"));
        /* T75: the SUB-MODE is part of the door, and an unknown name is refused.
         *
         * Two defects, both measured on 2026-10-23 while v1.20.5's Phase 5.5 was
         * run from the desk:
         *
         *  - "ft4" and "js8" were not names this action knew, and the final
         *    `else` sent every unknown name to the PANADAPTER. Asking for FT4
         *    therefore left the panadapter showing and answered {"ok":true} -
         *    the T67 shape, in the one action whose whole job is to be louder
         *    than a typo.
         *  - set_ft8_mode alone cannot do it either: it only leaves
         *    s_web_preset_hz for the FT8 screen's 1 Hz timer, which applies the
         *    frequency and sub-mode with the FT8 page still hidden and
         *    ft8_task not spawned. The dial moves, nothing decodes.
         *
         * So "ft4"/"js8" now raise the FT8 page AND ask for the sub-mode, which
         * is one call and makes Phase 5.5 steps 20d/20e runnable without the
         * operator. */
        if (scr) {
            /* Three pages now, so the bool form cannot express it. */
            /* ⛔ FT8 MUST ASK FOR THE SUB-MODE TOO (Randy N4OPI, 2026-10-27).
             * Raising the page alone leaves the sub-mode at whatever it was,
             * so "Switch to FT8" from the panadapter landed you in FT4 or JS8
             * if that is where you were last - his words, "picking FT8 takes
             * you to whatever FT/JS mode you were previously in". The ft4 and
             * js8 branches below have always done both; this one did not, and
             * the asymmetry is the bug. T75 added the sub-mode to those two
             * and left the default case looking like it needed nothing. */
            if      (!strcmp(scr, "ft8")) {
                ui_request_base_mode_m(UI_MODE_FT8);
                ft8_screen_view_request_preset(0, FT8_OP_MODE_FT8);
            }
            else if (!strcmp(scr, "ft4")) {
                ui_request_base_mode_m(UI_MODE_FT8);
                /* 0 = keep the dial, which the drain then moves to the FT4
                 * calling frequency for the protocol asked for. */
                ft8_screen_view_request_preset(0, FT8_OP_MODE_FT4);
            }
            else if (!strcmp(scr, "js8")) {
                /* Refused here as well as in ft8_op_mode_set(), exactly as
                 * set_ft8_mode does, so an unbuilt protocol never answers
                 * {"ok":true}. */
                if (!ftx_protocol_is_implemented(FTX_PROTOCOL_JS8)) {
                    cJSON_Delete(root);
                    httpd_resp_set_type(req, "application/json");
                    httpd_resp_sendstr(req,
                        "{\"ok\":false,\"error\":\"JS8 is not implemented in this build\"}");
                    return ESP_OK;
                }
                ui_request_base_mode_m(UI_MODE_FT8);
                ft8_screen_view_request_preset(0, FT8_OP_MODE_JS8);
            }
            else if (!strcmp(scr, "wspr")) {
                /* Refused, and SAID SO. /api/cmd answers an action it does not
                 * know with "unknown action" and HTTP 200, and CLAUDE.md
                 * records a whole evening lost to a silent no-op read as a
                 * result - so a gate that declines has to be louder than the
                 * typo it resembles. */
                /* NO LONGER REFUSED. Asking for the WSPR page IS asking
                 * for WSPR: ui_set_base_mode() turns wspr_en on when the page
                 * is selected, in the one place both surfaces go through, so
                 * the browser and the Tab5 cannot end up on different pages.
                 * The modes are mutually exclusive - choosing one stops the
                 * others - and a separate unlock in front of that only makes
                 * a menu entry that does nothing. */
                ui_request_base_mode_m(UI_MODE_WSPR);
            }
            else if (!strcmp(scr, "cw")) {
                /* ⛔ REFUSED ON THE CHANNEL THE CALLER USED. ui_set_base_mode()
                 * already turns this away, but it does it by returning - and a
                 * silent return here would answer {"ok":true} while nothing
                 * moved, which is the T67 shape this action exists to avoid.
                 *
                 * NOT self-enabling, unlike the "wspr" branch above: WSPR is a
                 * finished page whose flag is vestigial, the CW page is not.
                 * It keys the radio over CAT KY with no way to abort a message
                 * in flight, so asking for the page is not consent to that. */
                if (!settings_get_cw_page_en()) {
                    cJSON_Delete(root);
                    httpd_resp_set_type(req, "application/json");
                    httpd_resp_set_status(req, "403 Forbidden");
                    httpd_resp_sendstr(req,
                        "{\"ok\":false,\"error\":\"the CW page is off - "
                        "enable it with {\\\"action\\\":\\\"cw_enable\\\",\\\"on\\\":true}\"}");
                    return ESP_OK;
                }
                ui_request_base_mode_m(UI_MODE_CW);
            }
            else if (!strcmp(scr, "rtty")) {
                /* R006. RX only, so no gate: the page cannot key the radio. */
                const rtty_variant_t v = rtty_variant();
                if (v != RTTY_VAR_RTTY)
                    ui_request_rtty_variant(RTTY_VAR_RTTY);   /* the others have their own names */
                else ui_request_base_mode_m(UI_MODE_RTTY);
            }
            else if (!strcmp(scr, "psk31") && psk31_mode_enabled())   ui_request_rtty_variant(RTTY_VAR_PSK31);
            else if (!strcmp(scr, "olivia") && olivia_mode_enabled()) ui_request_rtty_variant(RTTY_VAR_OLIVIA);
            else if (!strcmp(scr, "sstv") && sstv_mode_enabled())     ui_request_rtty_variant(RTTY_VAR_SSTV);
            else if (!strcmp(scr, "wefax") && wefax_mode_enabled())   ui_request_rtty_variant(RTTY_VAR_WEFAX);
            else if (!strcmp(scr, "navtex") && navtex_mode_enabled()) ui_request_rtty_variant(RTTY_VAR_NAVTEX);
            else if (!strcmp(scr, "pan") || !strcmp(scr, "panadapter")) {
                ui_request_base_mode_m(UI_MODE_PANADAPTER);
            }
            else {
                /* Was: anything unknown -> the panadapter. A mistyped name is
                 * then indistinguishable from "go to the panadapter". */
                cJSON_Delete(root);
                httpd_resp_set_type(req, "application/json");
                httpd_resp_set_status(req, "400 Bad Request");
                httpd_resp_sendstr(req,
                    "{\"ok\":false,\"error\":\"screen must be pan, cw, rtty, ft8, ft4, js8, wspr, psk31, olivia, sstv, wefax or navtex\"}");
                return ESP_OK;
            }
        } else {
            cJSON_Delete(root);
            httpd_resp_set_type(req, "application/json");
            httpd_resp_set_status(req, "400 Bad Request");
            httpd_resp_sendstr(req,
                "{\"ok\":false,\"error\":\"screen required (pan, cw, rtty, ft8, ft4, js8, wspr, psk31, olivia, sstv, wefax or navtex)\"}");
            return ESP_OK;
        }
    } else if (action && strcmp(action, "reply") == 0) {
        // Reply to a decoded station from the browser - Phase 6 of web parity,
        // TX explicitly blessed by the operator. Deferred to the LVGL task like
        // cq_start; the outcome comes back through /api/status's ft8 block
        // (web_r), because a Tab5 toast is invisible from another room.
        const char *call = cJSON_GetStringValue(cJSON_GetObjectItem(root, "call"));
        /* ⛔ IN JS8 THIS SELECTS AND TRANSMITS NOTHING, and the gate is HERE
         * rather than only in the page.
         *
         * The page is cached and gzipped in flash, but a browser that has the
         * OLD page open keeps sending "reply" on every row click, and on that
         * page a click meant "transmit now". Gating in JavaScript alone would
         * leave the behaviour Ryan KK6DZB reported ("anytime I would click on
         * a call it would auto start sending the SNR") alive for every tab
         * that was open across the update - and the far end sees it as
         * Gyula HA3HZ did, as a station answering on its own.
         *
         * So the server decides. js8_target.h carries the whole reasoning. */
        if (call && call[0]) {
            if (ftx_protocol_is_js8(ft8_op_mode_protocol())) {
                js8_target_set(call);
            } else if (!ft8_screen_view_is_active()) {
                /* ⛔ T94: REFUSE HERE, NOT THROUGH /api/status.
                 *
                 * The deferred path writes "Not in FT8 mode" into web_r, and
                 * web_r is emitted only inside the ft8 block, which
                 * add_ft8_tx_status() only adds when the FT8 screen IS active -
                 * so the one refusal that exists to say "you are not in FT8"
                 * was suppressed by the very condition that produced it
                 * (measured on v1.20.5-66-ga919752a: {"ok":true}, the device
                 * log carries it, /api/status carries no ft8 block at all).
                 * The browser's two reads of web_r sit inside
                 * `screen === "ft8"` as well, so emitting it would not have
                 * been enough either.
                 *
                 * A POST answer needs neither half: the click is a
                 * request/response, the condition is known here and now, and
                 * ft8RowClicked() already owns the line that says what came of
                 * it. Same class as T82, where the browser threw every
                 * /api/term refusal away. */
                cJSON_Delete(root);
                httpd_resp_set_type(req, "application/json");
                httpd_resp_sendstr(req,
                    "{\"ok\":false,\"err\":\"Not in FT8 mode\"}");
                return ESP_OK;
            } else {
                /* "retarget": true is the browser's DOUBLE click - it may
                 * abandon a live exchange to take this station instead
                 * (Randy N4OPI). A single click still sends the ordinary
                 * pick, which keeps refusing while busy. */
                if (!tx_subnet_cmd_ok(req, root, "FT8/JS8 reply")) return ESP_OK;
                cJSON *rt = cJSON_GetObjectItem(root, "retarget");
                if (cJSON_IsTrue(rt)) ft8_screen_view_request_reply_retarget(call);
                else                  ft8_screen_view_request_reply(call);
            }
        }
    } else if (action && strcmp(action, "js8_select") == 0) {
        /* Select, or clear with an empty/absent call. The explicit action the
         * current page sends; "reply" above is the same thing for a page that
         * predates it. */
        const char *call = cJSON_GetStringValue(cJSON_GetObjectItem(root, "call"));
        js8_target_set(call);
    } else if (action && strcmp(action, "js8_snr") == 0) {
        /* The SNR macro. One message, armed - never the auto-sequencer, which
         * is what these buttons exist to replace. Deferred to the LVGL task
         * like every other arming path. */
        if (!tx_subnet_cmd_ok(req, root, "JS8 SNR report")) return ESP_OK;
        ft8_screen_view_request_js8_macro(0);
    } else if (action && strcmp(action, "js8_grid") == 0) {
        if (!tx_subnet_cmd_ok(req, root, "JS8 grid message")) return ESP_OK;
        ft8_screen_view_request_js8_macro(1);
    } else if (action && strcmp(action, "js8_cmd") == 0) {
        /* {"action":"js8_cmd","cmd":"GRID?"} - the macro sheet's directives,
         * the same twelve the Tab5 shows and by the same worker.
         *
         * ⛔ NOT VALIDATED HERE. js8_cmd_from_text() is the authority on
         * what has a directed form; a list in this file would be a second
         * copy of it and the two would drift. An unknown word comes back as
         * the encoder's own refusal, which is what the page should show. */
        const char *cmd = cJSON_GetStringValue(cJSON_GetObjectItem(root, "cmd"));
        if (!cmd || !cmd[0]) {
            httpd_resp_set_status(req, "400 Bad Request");
            httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"cmd required\"}");
            cJSON_Delete(root);   /* every early return owns root - 2026-11-11 sweep */
            return ESP_OK;
        }
        if (!tx_subnet_cmd_ok(req, root, "JS8 directive")) return ESP_OK;
        ft8_screen_view_request_js8_directive(cmd);
    } else if (action && strcmp(action, "js8_flush") == 0) {
        /* The browser's Flush. Ryan KK6DZB, 2026-10-14: "No flush button in
         * the webUI?" - the Tab5's JS8 tab bar has had one all along. It
         * empties the conversation the JS8 page draws; it does NOT touch the
         * ADIF log, the decode list or anything on the air. Deferred to the
         * LVGL tick so it is the same code path as the button. */
        ft8_screen_view_request_js8_flush();
        httpd_resp_sendstr(req, "{\"ok\":true}");
        cJSON_Delete(root);   /* every early return owns root - 2026-11-11 sweep */
        return ESP_OK;
    } else if (action && strcmp(action, "js8_submode") == 0) {
        /* {"action":"js8_submode","submode":0|1|2|4} - JS8Call's own NSUBMODE:
         * 0 Normal, 1 Fast, 2 Turbo, 4 Slow.
         *
         * ⛔ THIS IS NOT A QUALITY KNOB. Each submode is a different physical
         * layer - slot period, symbol rate, tone spacing and sync arrays all
         * change - so a station on Fast cannot hear a station on Normal at
         * all. Changing it mid-exchange would abandon whoever is being worked,
         * so it is refused while a QSO or a burst is live, the same rule the
         * band and mode controls follow.
         *
         * ⚠ Fast, Turbo and Slow have never been exchanged with a real
         * JS8Call station. They round-trip through our own encoder and decoder
         * (test/js8_submode_harness.c) and nothing more than that.
         *
         * The setting is clamped in settings.c, not here: NVS and an imported
         * config file are writers this handler never sees. */
        cJSON *sm = cJSON_GetObjectItem(root, "submode");
        int want = cJSON_IsNumber(sm) ? sm->valueint : 0;
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");

        /* ⛔ ONE RULE, THREE CONTROLS. The busy test and the value list used
         * to be written out here as well as in the drawer; js8_submode_set()
         * owns both now, and it is also what repaints the Tab5's MODE label -
         * Ryan KK6DZB set a submode from this page and then had no way to
         * see, on the device, why JS8 had stopped decoding. */
        const char *why = NULL;
        if (!js8_submode_set((uint8_t)want, &why)) {
            char err[160];
            snprintf(err, sizeof(err), "{\"ok\":false,\"err\":\"%s\"}",
                     why ? why : "refused");
            httpd_resp_sendstr(req, err);
            return ESP_OK;
        }
        {
            char out[128];
            snprintf(out, sizeof(out),
                     "{\"ok\":true,\"submode\":%u,\"name\":\"%s\",\"slot_ms\":%d}",
                     (unsigned)settings_get_js8_submode(),
                     ftx_protocol_label(ft8_op_mode_protocol()),
                     ftx_protocol_slot_ms(ft8_op_mode_protocol()));
            httpd_resp_sendstr(req, out);
        }
        return ESP_OK;
    } else if (action && strcmp(action, "js8_alt_submode") == 0) {
        /* {"action":"js8_alt_submode","submode":255|1|2|4} - T132. The
         * ALTERNATE JS8 submode decoded as well as the primary, on a duty
         * cycle, out of the audio the primary slot already captured. 255 is
         * off and is the default.
         *
         * ⛔ IT IS RECEIVE ONLY, and that is the whole safety property. An
         * alternate decode never reaches ft8_qso_advance(), the robot or TX
         * arming: the station is operating on the PRIMARY submode, and a Fast
         * decode advancing a Normal exchange could key the radio against the
         * wrong state. So unlike "js8_submode" above there is nothing to
         * refuse here - changing it does not touch the physical layer we
         * transmit on, and it is safe mid-QSO.
         *
         * ⚠ Fast, Turbo and Slow have never been exchanged with a real
         * JS8Call station; only our own encoder and decoder agree. This makes
         * them visible, it does not make them proven.
         *
         * Clamped in settings.c, not here, for the same reason the primary is:
         * NVS and an imported config file are writers this handler never
         * sees. A submode that cannot fit in the primary slot - Slow under a
         * 15 s primary - is accepted and then simply never selected, by
         * arithmetic in js8_alt_select(); the reply says so. */
        cJSON *sm = cJSON_GetObjectItem(root, "submode");
        int want = cJSON_IsNumber(sm) ? sm->valueint : 255;
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        settings_set_js8_alt_submode((uint8_t)want);
        {
            uint8_t got = settings_get_js8_alt_submode();
            ftx_protocol_t prim = ft8_op_mode_protocol();
            bool fits = (got != 255) &&
                        js8_alt_fits(prim, js8_alt_proto_for_submode(got));
            char out[192];
            snprintf(out, sizeof(out),
                     "{\"ok\":true,\"submode\":%u,\"name\":\"%s\",\"fits\":%s}",
                     (unsigned)got,
                     got == 255 ? "off"
                                : ftx_protocol_label(js8_alt_proto_for_submode(got)),
                     fits ? "true" : "false");
            httpd_resp_sendstr(req, out);
        }
        return ESP_OK;
    } else if (action && strcmp(action, "recall_cancel") == 0) {
        // Forget pending automatic re-calls (issue #27). A stop: no interlock.
        const char *c = cJSON_GetStringValue(cJSON_GetObjectItem(root, "call"));
        // Falls through to the shared tail, which frees root and answers ok.
        (void)ft8_qso_recall_cancel(c);
    } else if (action && strcmp(action, "qso_override") == 0) {
        // Mid-QSO override from the browser (#205, Randy N4OPI). Same deferral as
        // "reply": the QSO machine belongs to the LVGL task, and the outcome comes
        // back through /api/status's ft8 block because a Tab5 toast is invisible
        // from another room.
        const char *w = cJSON_GetStringValue(cJSON_GetObjectItem(root, "what"));
        int what = 0;
        if (w) {
            if      (!strcmp(w, "resend")) what = 1;
            else if (!strcmp(w, "rr73"))   what = 2;
            else if (!strcmp(w, "73"))     what = 3;
            else if (!strcmp(w, "cancel")) what = 4;
            else if (!strcmp(w, "pause"))  what = 5;   /* Randy N4OPI: he works remote */
            else if (!strcmp(w, "skip"))   what = 6;   /* Randy N4OPI: give up on THIS caller, keep answering */
        }
        if (!what) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                "what must be resend, rr73, 73, cancel, pause or skip");
            return ESP_FAIL;
        }
        /* The same T94 refusal as "reply" above, for the same reason: the
         * deferred handler's "Not in FT8 mode" goes into web_r, which nothing
         * off the FT8 screen can read. */
        if (!ft8_screen_view_is_active()) {
            cJSON_Delete(root);
            httpd_resp_set_type(req, "application/json");
            httpd_resp_sendstr(req,
                "{\"ok\":false,\"err\":\"Not in FT8 mode\"}");
            return ESP_OK;
        }
        /* T206: only the three that TRANSMIT. cancel (4), pause (5) and skip
         * (6) are how a remote operator STOPS the station, and the interlock
         * must never be the reason a transmitter stays keyed. */
        if (what >= 1 && what <= 3 &&
            !tx_subnet_cmd_ok(req, root, "FT8 override (transmits)")) return ESP_OK;
        ft8_screen_view_request_override(what);
    } else if (action && strcmp(action, "sd_eject") == 0) {
        /* ⭐ PUT THE CARD DOWN SO IT CAN BE TAKEN OUT SAFELY.
         *
         * Pulling a mounted card is the same mid-transaction removal that an
         * abrupt reset performs, and that is what costs five failed mount
         * attempts on the NEXT boot - measured 2026-10-03, and it is the card
         * you are about to take somewhere else that pays for it.
         *
         * prepare_for_flash does this too, but it also releases the USB host,
         * which means a QMX power cycle for what should be a card swap. This
         * is the SD half on its own.
         *
         * ⚠ After swapping, RESET the Tab5 rather than waiting: the hot-insert
         * retry runs on MOUNT_RETRY_MS, which is five minutes.
         *
         *   {"action":"sd_eject"} */
        ESP_LOGW(TAG, "sd_eject: unmounting on request - safe to remove the card");
        sd_archive_shutdown();
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true,\"mounted\":false}");
        return ESP_OK;
    } else if (action && strcmp(action, "prepare_for_flash") == 0) {
        /* ⛔ CLOSES THE ONE GAP THE SHUTDOWN HANDLERS CANNOT.
         *
         * esp_register_shutdown_handler() covers every reboot the firmware
         * initiates, and nothing else: esptool resets the chip from outside
         * with no warning at all. So the USB teardown and the SD teardown both
         * get skipped on exactly the reboot we perform most often - a reflash.
         *
         * The SD card is the one that cannot be put right afterwards. It keeps
         * its own internal state across an SoC reset and the Tab5 has no
         * software control of its power rail, so a card caught mid-transaction
         * stays unreachable until the whole board is powered down. Measured on
         * the bench 2026-10-03 across six reflashes in an afternoon: boot
         * mounts needed 4 attempts, then 5, then more than 5 - the card was
         * never corrupted, it was never let go of.
         *
         * So: ask for the teardown over the network FIRST, then reset the chip.
         * tools/bench.ps1 does this before every flash. The device is left
         * idle and running - this does NOT reboot - so if the flash never
         * comes, a restart puts everything back. */
        ESP_LOGW(TAG, "prepare_for_flash: releasing the SD card and the USB "
                      "host so an external reset cannot catch them mid-transaction");
        sd_archive_shutdown();
        usb_shutdown_graceful();
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true,\"ready\":true}");
        return ESP_OK;
    } else if (action && strcmp(action, "wifi_kill_c6") == 0) {
        /* ⛔ DEV HOOK, AND IT NEEDS SAYING OUT LOUD TO WORK.
         *
         * This takes WiFi down and it does not come back without a restart,
         * so it must not be reachable by a stray tap, a browser replaying a
         * request, or anyone idly probing /api/cmd on the LAN. The confirm
         * string is the gate: nobody types it by accident, and it keeps the
         * hook usable on a shipping unit, which matters - if a fault ever
         * needs reproducing on an operator's own Tab5, asking them to post
         * one curl is far better than building them a special firmware.
         *
         *   {"action":"wifi_kill_c6","confirm":"yes-kill-wifi"} */
        const char *cfm = cJSON_GetStringValue(cJSON_GetObjectItem(root, "confirm"));
        if (!cfm || strcmp(cfm, "yes-kill-wifi") != 0) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                "wifi_kill_c6 takes WiFi down until the Tab5 is restarted - "
                "repeat with {\"confirm\":\"yes-kill-wifi\"} if that is what you want");
            return ESP_FAIL;
        }
        wifi_debug_kill_c6();
    } else if (action && strcmp(action, "band_scan_restore_test") == 0) {
        /* ⛔ DEV HOOK, and the only way the band-scan restore has ever run.
         *
         * The restore (819fbd9, John W5JSS) fires only when the QMX's "Band
         * config." menus move the dial, and on the bench QMX they do not -
         * frequency and mode read identical before and after every scan - so
         * the branch is unreachable here however many link-ups are watched.
         * This calls the REAL restore with a "where the scan found it" of the
         * caller's choosing: give it a frequency the radio is NOT on and the
         * FA;/MD; writes go out and the dial moves.
         *
         * It is not a simulation of the restore, it IS the restore, which is
         * the point - a simulation would prove the simulation.
         *
         *   {"action":"band_scan_restore_test","hz":14097000,"mode":"6"}
         *
         * No TX. Touches VFO A and the mode, nothing else. */
        const char *md = cJSON_GetStringValue(cJSON_GetObjectItem(root, "mode"));
        double argv;
        if (!cmd_num_arg(req, root, "hz", &argv)) { cJSON_Delete(root); return ESP_FAIL; }
        cat_band_scan_restore_test((uint32_t)argv, md ? md[0] : 0);
    } else if (action && strcmp(action, "trip_swr") == 0) {
        /* Hidden dev action, same family as gp_probe and ta_probe: RAISE the
         * station SWR latch, so the refusal path can be exercised without a
         * bad antenna.
         *
         * ⛔ IT EXISTS BECAUSE THE TRIP CANNOT OTHERWISE BE FIRED ON A HEALTHY
         * STATION. settings_set_swr_limit_x10() clamps the limit to a floor of
         * 1.5:1, and a well-matched bench reads 1.2 - so "set the limit low and
         * transmit" cannot reach the comparison, and keying the radio to find
         * that out proves nothing. This raises the SAME flag a real trip
         * raises, through the same function, so everything downstream - the
         * WSPR refusal before key-down, ft8_tx_arm()'s refusal, the Tab5
         * prompt, the web banner - is the real path and not a simulation.
         *
         * It does NOT prove the mid-burst CUT, which only a genuine mismatch
         * (or a build with the clamp floor lowered) can reach. Do not cite it
         * for that.
         *
         * {"action":"trip_swr"} or {"action":"trip_swr","swr":5.1} */
        cJSON *sj = cJSON_GetObjectItem(root, "swr");
        float sw = cJSON_IsNumber(sj) ? (float)sj->valuedouble : 5.1f;
        ft8_tx_trip_swr(sw);
        ESP_LOGW("webserver", "DEV: SWR latch raised at %.1f:1 by /api/cmd - "
                              "transmit is now refused until it is cleared", (double)sw);
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        {
            char out[96];
            float t = 0.0f;
            snprintf(out, sizeof(out), "{\"ok\":true,\"tripped\":%s,\"swr\":%.2f}",
                     ft8_tx_swr_tripped(&t) ? "true" : "false", (double)t);
            httpd_resp_sendstr(req, out);
        }
        return ESP_OK;
    } else if (action && strcmp(action, "clear_swr") == 0) {
        // The web equivalent of tapping the Tab5's own SWR-fault prompt
        // (Randy N4OPI: the web UI had no way to see the fault OR clear it).
        // ft8_tx_clear_swr_trip() is a plain flag clear, safe from any task.
        ft8_tx_clear_swr_trip();
    } else if (action && strcmp(action, "tune_start") == 0) {
        if (!tx_subnet_cmd_ok(req, root, "Antenna Tune")) return ESP_OK;
        char tune_err[220] = "";
        if (!web_tune_start(req, tune_err, sizeof tune_err)) {
            cJSON_Delete(root);
            /* Its own reason when it has one (the interlock writes one), rather
             * than the firmware-version sentence for every possible refusal. */
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, tune_err[0] ? tune_err :
                "Tune needs QMX firmware 1.04+ and an idle transmitter");
            return ESP_FAIL;
        }
    } else if (action && strcmp(action, "tune_stop") == 0) {
        web_tune_stop(true);
    } else if (action && strcmp(action, "greylist_clear") == 0) {
        // Un-list the AUTO-timeout entries - band conditions change, and a
        // station the software set aside an hour ago may be perfectly
        // workable now.
        //
        // ⛔ 2026-11-06 (Randy N4OPI): the no-call branch used to be
        // ft8_greylist_clear_all(), which wiped hand skips too - "if I click
        // clear for the Grey listed line, it also clears the Skipped by you
        // line". Now scoped to clear_auto(), the inverse of skip_clear's
        // clear_skipped(), matching what ft8_greylist_get_all() now actually
        // shows on this line (see that function's comment).
        //
        // An optional "call" still clears just that one station, from EITHER
        // list - added with the Skip button (T43), unaffected by this fix.
        const char *gcall = cJSON_GetStringValue(cJSON_GetObjectItem(root, "call"));
        if (gcall && gcall[0]) ft8_greylist_clear(gcall);
        else                   ft8_greylist_clear_auto();
    } else if (action && strcmp(action, "mute") == 0) {
        /* Instant speaker mute (Samuel W7STF). {"action":"mute","on":true},
         * or omit "on" to toggle - a single button needs one call, not two.
         * Answers with the state it ended in, so a button can never show the
         * opposite of what the speaker is doing. */
        cJSON *jm = cJSON_GetObjectItem(root, "on");
        rx_audio_set_muted(cJSON_IsBool(jm) ? cJSON_IsTrue(jm)
                                            : !rx_audio_is_muted());
        cJSON_Delete(root);
        char body[48];
        snprintf(body, sizeof(body), "{\"ok\":true,\"muted\":%s}",
                 rx_audio_is_muted() ? "true" : "false");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "skip_clear") == 0) {
        /* Clear the HAND-SKIP list only, leaving timeout entries in place -
         * the Clear button beside Randy's list. Deliberately not
         * greylist_clear with no call, which would also un-skip every station
         * the software had set aside for not hearing us. */
        ft8_greylist_clear_skipped();
    } else if (action && strcmp(action, "help") == 0) {
        // Open the Tab5's own manual at a page (and optionally a heading), the
        // same call the context-help buttons make. Sending someone to the right
        // page from the browser is squarely in the parity theme, and it is also
        // the only way to see a Reader change without a finger on the glass.
        //
        // display_lock is recursive and safe cross-thread - the same reason
        // ui_toast() takes it when the decode task calls it.
        const char *page = cJSON_GetStringValue(cJSON_GetObjectItem(root, "page"));
        const char *anch = cJSON_GetStringValue(cJSON_GetObjectItem(root, "anchor"));
        if (!page || !page[0]) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "help needs a page");
            return ESP_FAIL;
        }
        if (display_lock(500)) {
            reader_view_open_help(page, anch);
            display_unlock();
        } else display_busy = true;
    } else if (action && strcmp(action, "pause") == 0) {
        // Release the radio to its own front panel (Stan's pause button, via
        // Samuel W7STF). Reachable from the browser as well as the drawer for
        // the same reason everything else is: the operator may be at the radio
        // with the Tab5 across the room, which is precisely when they want the
        // Tab5 to stop talking.
        ui_set_cat_paused(true);
    } else if (action && strcmp(action, "resume") == 0) {
        ui_set_cat_paused(false);
    } else if (action && strcmp(action, "usb_shutdown") == 0) {
        // Orderly USB teardown before the operator re-flashes (see
        // util/usb_shutdown.h). Blocking and bounded; the browser gets its
        // {"ok":true} once the radio is safely off the bus.
        usb_shutdown_graceful();
    } else if (action && strcmp(action, "usb_replug") == 0) {
        // Hidden dev/recovery action: emulate a physical USB-A unplug/replug
        // (root-port power cycle + VBUS cut). Optional "off_ms" (200..8000).
        cJSON *item = cJSON_GetObjectItem(root, "off_ms");
        uint32_t off_ms = cJSON_IsNumber(item) ? (uint32_t)item->valuedouble : 2000;
        usb_replug(off_ms);
    } else if (action && strcmp(action, "gpio_pulse") == 0) {
        // Remote relay pulse - Randy N4OPI's request: a QMX power-cycled
        // through a home-automation relay wired to its PWR_ON/GND jack, so a
        // remote firmware upgrade (which wedges the QMX, per #74) can be
        // followed up without anyone physically at the bench. gpio_relay.c
        // does the actual whitelisting/bounds-checking; this handler only
        // pulls the three parameters out of the body and reports what
        // happened - it does not repeat those checks.
        cJSON *pin_j   = cJSON_GetObjectItem(root, "pin");
        cJSON *level_j = cJSON_GetObjectItem(root, "level");
        cJSON *ms_j    = cJSON_GetObjectItem(root, "ms");
        if (!cJSON_IsNumber(pin_j) || !cJSON_IsNumber(level_j) || !cJSON_IsNumber(ms_j)) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                "gpio_pulse needs numeric pin, level and ms");
            return ESP_FAIL;
        }
        char err[64] = "";
        bool ok = gpio_relay_pulse((uint8_t)pin_j->valuedouble, level_j->valuedouble != 0,
                                    (uint16_t)ms_j->valuedouble, err, sizeof(err));
        // Remember what actually fired, so the form restores this station's
        // real wiring next time. Saved only on a pulse the device ACCEPTED -
        // storing a refused combination would put a setting that can never
        // work back in front of the operator.
        if (ok) settings_set_gpio_relay((uint8_t)pin_j->valuedouble,
                                        level_j->valuedouble != 0,
                                        (uint16_t)ms_j->valuedouble);
        if (!ok) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, err[0] ? err : "refused");
            return ESP_FAIL;
        }
    } else if (action && strcmp(action, "gpio_power_cycle") == 0) {
        // Randy N4OPI's follow-up: a plain gpio_pulse on PWR_ON only TOGGLES
        // the QMX, so remotely it is a coin toss whether the click just
        // turned it off or back on, with nothing saying which. This runs the
        // deterministic sequence he asked for (off-pulse, wait, on-pulse,
        // wait, confirm CAT) - gpio_relay.c does the actual state machine;
        // this handler only starts it and reports whether it accepted.
        cJSON *pin_j   = cJSON_GetObjectItem(root, "pin");
        cJSON *level_j = cJSON_GetObjectItem(root, "level");
        cJSON *ms_j    = cJSON_GetObjectItem(root, "ms");
        if (!cJSON_IsNumber(pin_j) || !cJSON_IsNumber(level_j) || !cJSON_IsNumber(ms_j)) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                "gpio_power_cycle needs numeric pin, level and ms");
            return ESP_FAIL;
        }
        char err[64] = "";
        bool ok = gpio_relay_power_cycle_start((uint8_t)pin_j->valuedouble, level_j->valuedouble != 0,
                                                (uint16_t)ms_j->valuedouble, err, sizeof(err));
        // Same wiring-memory as gpio_pulse, and for the same reason - the
        // pin/polarity are a fact about the station, not this one request.
        if (ok) settings_set_gpio_relay((uint8_t)pin_j->valuedouble,
                                        level_j->valuedouble != 0,
                                        (uint16_t)ms_j->valuedouble);
        if (!ok) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, err[0] ? err : "refused");
            return ESP_FAIL;
        }
    } else if (action && strcmp(action, "drawer") == 0) {
        // Hidden dev action, like resmon below: open or close the Tab5's own
        // settings drawer. No web UI element references it - the browser has
        // its own Settings. It exists so a drawer layout change can be checked
        // on a screenshot instead of being taken on trust.
        cJSON *o = cJSON_GetObjectItem(root, "open");
        bool want = cJSON_IsBool(o) ? cJSON_IsTrue(o) : true;
        cJSON *ex = cJSON_GetObjectItem(root, "expert");
        cJSON *sy = cJSON_GetObjectItem(root, "scroll_y");
        if (display_lock(500)) {
            if (cJSON_IsBool(ex)) ui_set_drawer_expert(cJSON_IsTrue(ex));
            ui_set_drawer_open(want);
            // After open (which always scrolls to the top), so a section below
            // the fold can be brought into a screenshot.
            if (want && cJSON_IsNumber(sy)) ui_set_drawer_scroll_y((int)sy->valuedouble);
            display_unlock();
        } else display_busy = true;
    } else if (action && strcmp(action, "term_view") == 0) {
        // Hidden dev action, same reason as "drawer" above: open or close the
        // Tab5's own Radio-menus screen so its layout can be checked on a
        // screenshot rather than by asking the operator to tap it. No web UI
        // element references it - the browser has its own terminal page.
        cJSON *o = cJSON_GetObjectItem(root, "open");
        bool want = cJSON_IsBool(o) ? cJSON_IsTrue(o) : true;
        if (display_lock(500)) {
            if (want) qmx_term_view_open();
            else      qmx_term_view_close();
            /* Optional "keyboard":true/false - dev aid so the on-screen QWERTY can
             * be screenshotted; its toggle is a touch target with no API. */
            cJSON *kbj = cJSON_GetObjectItem(root, "keyboard");
            if (cJSON_IsBool(kbj)) qmx_term_view_set_keyboard(cJSON_IsTrue(kbj));
            display_unlock();
        } else display_busy = true;
    } else if (action && strcmp(action, "gps_view") == 0) {
        /* Hidden dev action, same reason as "term_view" above: open or close
         * the GPS page from here, so its layout can be checked on a screenshot
         * instead of asking the operator to tap the UTC field. The reply says
         * whether it actually opened - it refuses when no GNSS receiver is
         * disciplining the clock, and that refusal is the thing worth seeing.
         *   {"action":"gps_view","open":true} */
        cJSON *o = cJSON_GetObjectItem(root, "open");
        bool want = cJSON_IsBool(o) ? cJSON_IsTrue(o) : true;
        bool avail = gps_status_view_available();
        bool open_now = false, locked = false;
        if (display_lock(500)) {
            locked = true;
            if (want) gps_status_view_open();
            else      gps_status_view_close();
            open_now = gps_status_view_is_open();
            display_unlock();
        }
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        char out[128];
        snprintf(out, sizeof(out), "{\"ok\":%s,\"open\":%s,\"source_available\":%s%s}",
                 locked ? "true" : "false",
                 open_now ? "true" : "false", avail ? "true" : "false",
                 locked ? "" : ",\"error\":\"display busy\"");
        httpd_resp_sendstr(req, out);
        return ESP_OK;
    } else if (action && strcmp(action, "time_redetect") == 0) {
        // Developer escape hatch: re-arm the once-per-boot QMX GPS auto-detection.
        // See time_sync_force_redetect() for why a reboot is not a usable way to
        // re-trigger it on a bench with the radio attached.
        time_sync_force_redetect();
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true}");
        return ESP_OK;
    } else if (action && strcmp(action, "gp_sync") == 0) {
        /* Dev: run the CAT GP time path NOW instead of waiting out the 5-minute
         * periodic pass. The offset of a GPS source against SNTP is a SERIES,
         * not a sample, and at one tick per 5 minutes a series is half an hour. */
        bool ok = time_sync_try_qmx_gp();
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        char out[64];
        snprintf(out, sizeof(out), "{\"ok\":true,\"applied\":%s}", ok ? "true" : "false");
        httpd_resp_sendstr(req, out);
        return ESP_OK;
    } else if (action && strcmp(action, "gp_probe") == 0) {
        /* Dev: characterise GP; itself - does its time field advance at 1 Hz,
         * and how late is its second boundary. Reads only; sets no clock.
         * Optional "secs" (1..10, default 4). See cat_gps_gp_probe(). */
        cJSON *sj = cJSON_GetObjectItem(root, "secs");
        cJSON *gj = cJSON_GetObjectItem(root, "gap_ms");
        cJSON *tj = cJSON_GetObjectItem(root, "tm");
        int  secs   = cJSON_IsNumber(sj) ? sj->valueint : 4;
        int  gap_ms = cJSON_IsNumber(gj) ? gj->valueint : 0;
        bool use_tm = cJSON_IsTrue(tj);
        cJSON_Delete(root);
        cat_gp_probe_t *pr = calloc(1, sizeof(*pr));
        if (!pr) { httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no mem"); return ESP_FAIL; }
        esp_err_t perr = cat_gps_gp_probe(secs, gap_ms, use_tm, pr);

        cJSON *res = cJSON_CreateObject();
        cJSON_AddBoolToObject(res, "ok", perr == ESP_OK);
        cJSON_AddNumberToObject(res, "err", perr);
        cJSON_AddStringToObject(res, "src", use_tm ? "TM" : "GP");
        cJSON_AddNumberToObject(res, "gap_ms", gap_ms);
        cJSON_AddNumberToObject(res, "polls", pr->polls);
        cJSON_AddNumberToObject(res, "readings", pr->n);
        /* Every reading, so a held value is visible instead of averaged away. */
        cJSON *rd = cJSON_AddArrayToObject(res, "t_ms");
        cJSON *ss = cJSON_AddArrayToObject(res, "ss");
        for (int i = 0; i < pr->n; i++) {
            cJSON_AddItemToArray(rd, cJSON_CreateNumber(pr->t_ms[i]));
            cJSON_AddItemToArray(ss, cJSON_CreateNumber(pr->ss[i]));
        }
        cJSON *fl = cJSON_AddArrayToObject(res, "flips");
        for (int k = 0; k < pr->nflip; k++) {
            cJSON *f = cJSON_CreateObject();
            cJSON_AddNumberToObject(f, "t_ms",       pr->flip_t_ms[k]);
            cJSON_AddNumberToObject(f, "ss",         pr->flip_ss[k]);
            cJSON_AddNumberToObject(f, "bracket_ms", pr->bracket_ms[k]);
            cJSON_AddNumberToObject(f, "step_ms",    pr->step_ms[k]);
            cJSON_AddNumberToObject(f, "delta_ms",   pr->delta_ms[k]);
            cJSON_AddItemToArray(fl, f);
        }
        free(pr);
        char *txt = cJSON_PrintUnformatted(res);
        cJSON_Delete(res);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, txt ? txt : "{\"ok\":false}");
        free(txt);
        return ESP_OK;
    } else if (action && strcmp(action, "ta_probe") == 0) {
        /* M2 (docs/js8-feasibility.md): how long does one TA; write take, and
         * how late does it get issued, at a given cadence. Decides whether JS8
         * Fast's 80 ms symbol period is reachable over CAT tone-stepping.
         *
         * ⭐ DOES NOT KEY THE RADIO - no TX; is sent, so TA only sets the
         * tone register. Safe with an antenna connected. See cat.h.
         *
         * {"action":"ta_probe","count":300,"interval_ms":80,"logged":false} */
        cJSON *cj = cJSON_GetObjectItem(root, "count");
        cJSON *ij = cJSON_GetObjectItem(root, "interval_ms");
        cJSON *lj = cJSON_GetObjectItem(root, "logged");
        int  count    = cJSON_IsNumber(cj) ? cj->valueint : 300;
        int  interval = cJSON_IsNumber(ij) ? ij->valueint : 80;
        bool logged   = cJSON_IsTrue(lj);
        cJSON_Delete(root);

        cat_ta_probe_t *pr = calloc(1, sizeof(*pr));
        if (!pr) { httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no mem"); return ESP_FAIL; }
        esp_err_t perr = cat_ta_latency_probe(count, interval, logged, pr);

        cJSON *res = cJSON_CreateObject();
        cJSON_AddBoolToObject(res, "ok", perr == ESP_OK);
        cJSON_AddNumberToObject(res, "err", perr);
        cJSON_AddNumberToObject(res, "interval_ms", pr->interval_ms);
        cJSON_AddBoolToObject(res, "logged", pr->logged);
        cJSON_AddNumberToObject(res, "n", pr->n);
        cJSON_AddNumberToObject(res, "fails", pr->fails);
        /* Every sample, not a summary: a distribution with a tail is the whole
         * point, and an average would hide exactly the writes that break a
         * symbol. The firmware log carries the percentiles as well. */
        cJSON *w = cJSON_AddArrayToObject(res, "w_us");
        cJSON *sl = cJSON_AddArrayToObject(res, "slip_us");
        for (int i = 0; i < pr->n; i++) {
            cJSON_AddItemToArray(w,  cJSON_CreateNumber(pr->w_us[i]));
            cJSON_AddItemToArray(sl, cJSON_CreateNumber(pr->slip_us[i]));
        }
        free(pr);
        char *txt = cJSON_PrintUnformatted(res);
        cJSON_Delete(res);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, txt ? txt : "{\"ok\":false}");
        free(txt);
        return ESP_OK;
    } else if (action && strcmp(action, "rtty_send") == 0) {
        /* R010 RTTY TX (docs/rtty-tx-design.md). ⛔ KEYS THE RADIO when idle;
         * appends while an over runs. Refusals, the dial move and the band
         * guard live in rtty_tx_send().
         *   {"action":"rtty_send","text":"CQ CQ DE ...","end":true}
         *   {"action":"rtty_send","macro":"cq"}   (cq | answer | exch | 73)
         * "test":true sends R009's fixed text (THE QUICK BROWN FOX ... DE call)
         * once, end of over after it - the on-air check with fldigi. */
        /* "macro":"cq"|"answer"|"exch"|"73" - the Tab5's four buttons, built
         * by rtty_tx_macro() so both surfaces send the same text. */
        if (!tx_subnet_cmd_ok(req, root, "RTTY TX")) return ESP_OK;
        cJSON *mj = cJSON_GetObjectItem(root, "macro");
        if (cJSON_IsString(mj)) {
            static const char *const MN[4] = { "cq", "answer", "exch", "73" };
            int m = -1;
            for (int i = 0; i < 4; i++) if (!strcmp(mj->valuestring, MN[i])) m = i;
            cJSON_Delete(root);
            char merr[160] = "unknown macro (cq, answer, exch, 73)";
            esp_err_t mr = m < 0 ? ESP_ERR_INVALID_ARG : rtty_tx_macro((rtty_msg_t)m, merr, sizeof merr);
            cJSON *res = cJSON_CreateObject();
            cJSON_AddBoolToObject(res, "ok", mr == ESP_OK);
            if (mr != ESP_OK) cJSON_AddStringToObject(res, "error", merr);
            char *txt = cJSON_PrintUnformatted(res);
            cJSON_Delete(res);
            httpd_resp_set_type(req, "application/json");
            httpd_resp_sendstr(req, txt ? txt : "{\"ok\":false}");
            free(txt);
            return ESP_OK;
        }
        static EXT_RAM_BSS_ATTR char ttext[600];
        cJSON *tj = cJSON_GetObjectItem(root, "text");
        bool end = !cJSON_IsFalse(cJSON_GetObjectItem(root, "end"));
        if (cJSON_IsTrue(cJSON_GetObjectItem(root, "test"))) {
            char call[16]; settings_get_my_callsign(call, sizeof call);
            snprintf(ttext, sizeof ttext,
                     "RYRYRYRYRY THE QUICK BROWN FOX JUMPS OVER THE LAZY DOG 0123456789 DE %s %s\n"
                     "RYRYRYRYRY THE QUICK BROWN FOX JUMPS OVER THE LAZY DOG 0123456789 DE %s %s\n",
                     call, call, call, call);
        } else {
            snprintf(ttext, sizeof ttext, "%s", cJSON_IsString(tj) ? tj->valuestring : "");
        }
        cJSON_Delete(root);
        char terr[160] = "";
        esp_err_t terr_code = rtty_tx_send(ttext, end, terr, sizeof terr);
        cJSON *res = cJSON_CreateObject();
        cJSON_AddBoolToObject(res, "ok", terr_code == ESP_OK);
        if (terr_code != ESP_OK) cJSON_AddStringToObject(res, "error", terr);
        char *txt = cJSON_PrintUnformatted(res);
        cJSON_Delete(res);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, txt ? txt : "{\"ok\":false}");
        free(txt);
        return ESP_OK;
    } else if (action && strcmp(action, "rtty_log") == 0) {
        /* R030. The web page's confirmation dialog pressed Log - never sent
         * without the operator seeing the fields, the Tab5's rule.
         *   {"action":"rtty_log","call":"DK2OY","rst_sent":"599","rst_rcvd":"599",
         *    "stx":"013","srx":"1340"}
         * MODE RTTY, the dial frequency and the time come from the device.
         * On success the station is cleared, here and on the Tab5. */
        char call[16] = "", rs[8] = "", rr[8] = "", xs[16] = "", xr[16] = "";
        struct { const char *k; char *d; size_t n; } F[] = {
            { "call", call, sizeof call }, { "rst_sent", rs, sizeof rs }, { "rst_rcvd", rr, sizeof rr },
            { "stx", xs, sizeof xs }, { "srx", xr, sizeof xr } };
        for (size_t i = 0; i < sizeof F / sizeof F[0]; i++) {
            const char *v = cJSON_GetStringValue(cJSON_GetObjectItem(root, F[i].k));
            size_t n = 0;
            if (v) {
                while (*v == ' ') v++;
                while (*v && n + 1 < F[i].n) { char ch = *v++; F[i].d[n++] = (ch >= 'a' && ch <= 'z') ? (char)(ch - 32) : ch; }
                while (n && F[i].d[n - 1] == ' ') n--;
            }
            F[i].d[n] = 0;
        }
        cJSON_Delete(root);
        char lerr[96] = "";
        bool ok = rtty_log_record(call, rs, rr, xs, xr, lerr, sizeof lerr);
        if (ok) rtty_tx_set_call("");
        cJSON *res = cJSON_CreateObject();
        cJSON_AddBoolToObject(res, "ok", ok);
        if (ok) cJSON_AddNumberToObject(res, "count", adif_log_count());
        else    cJSON_AddStringToObject(res, "error", lerr);
        char *txt = cJSON_PrintUnformatted(res);
        cJSON_Delete(res);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, txt ? txt : "{\"ok\":false}");
        free(txt);
        return ESP_OK;
    } else if (action && strcmp(action, "rtty_contest") == 0) {
        /* R030 contest settings, the Tab5's contest dialog:
         *   {"action":"rtty_contest","on":true,"name":"WAE-DX-RTTY","next":13,"exch":""}
         * Each key is optional. */
        settings_rtty_contest_t c;
        settings_get_rtty_contest(&c);
        bool was_on = c.on;
        char was_name[sizeof c.name];
        snprintf(was_name, sizeof was_name, "%s", c.name);
        cJSON *j;
        if (cJSON_IsBool(j = cJSON_GetObjectItem(root, "on"))) c.on = cJSON_IsTrue(j);
        if (cJSON_IsString(j = cJSON_GetObjectItem(root, "name"))) snprintf(c.name, sizeof c.name, "%s", j->valuestring);
        if (cJSON_IsString(j = cJSON_GetObjectItem(root, "exch"))) snprintf(c.exch, sizeof c.exch, "%s", j->valuestring);
        if (cJSON_IsNumber(j = cJSON_GetObjectItem(root, "next")) && j->valuedouble >= 1 && j->valuedouble <= 9999)
            c.serial_next = (uint16_t)j->valuedouble;
        cJSON_Delete(root);
        for (char *p = c.name; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 32;
        for (char *p = c.exch; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 32;
        settings_set_rtty_contest(&c);
        if (was_on != (bool)c.on || strcmp(was_name, c.name)) rtty_log_contest_changed();
        ESP_LOGI(TAG, "web: rtty contest %s '%s' next %u exch '%s'", c.on ? "ON" : "off", c.name,
                 (unsigned)c.serial_next, c.exch);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true}");
        return ESP_OK;
    } else if (action && strcmp(action, "rtty_word") == 0) {
        /* R030 tap-to-fill: which log field a clicked word belongs in - the
         * same classifier as the Tab5 (rtty_qso_word, then the call shape).
         *   {"action":"rtty_word","word":"TOO"} -> {"kind":"rst","value":"599"} */
        char w[24] = "";
        const char *v = cJSON_GetStringValue(cJSON_GetObjectItem(root, "word"));
        if (v) {
            size_t n = 0;
            while (*v && n + 1 < sizeof w) { char ch = *v++; w[n++] = (ch >= 'a' && ch <= 'z') ? (char)(ch - 32) : ch; }
            w[n] = 0;
        }
        cJSON_Delete(root);
        char val[16] = "";
        const char *kind = "none";
        rtty_word_t k = rtty_qso_word(w, val, sizeof val);
        if (k == RTTY_WORD_RST)            kind = "rst";
        else if (cw_call_structure_ok(w)) { kind = "call"; snprintf(val, sizeof val, "%s", w); }
        else if (k == RTTY_WORD_EXCH)      kind = "exch";
        cJSON *res = cJSON_CreateObject();
        cJSON_AddStringToObject(res, "kind", kind);
        cJSON_AddStringToObject(res, "value", val);
        char *txt = cJSON_PrintUnformatted(res);
        cJSON_Delete(res);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, txt ? txt : "{\"kind\":\"none\"}");
        free(txt);
        return ESP_OK;
    } else if (action && strcmp(action, "rtty_stop") == 0) {
        cJSON_Delete(root);
        rtty_tx_stop();
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true}");
        return ESP_OK;
    } else if (action && strcmp(action, "update_check") == 0) {
        // Force the periodic check to run now rather than waiting out the
        // interval. Makes "did the release land?" answerable in seconds
        // instead of minutes, and makes the whole update path testable.
        update_check_now();
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true,\"note\":\"checking now\"}");
        return ESP_OK;
    } else if (action && strcmp(action, "ota_install") == 0) {
        // #218: install a firmware release from the device. OPERATOR-INITIATED
        // ONLY - see ota_update.h for why this must never become automatic
        // (applying it reboots the Tab5, which with the radio attached is the
        // #74 trigger and leaves the QMX needing a power cycle).
        //
        // ota_update_start() refuses while transmitting or mid-QSO; the reason
        // comes back as text so the browser can say WHY rather than just fail.
        const char *url = cJSON_GetStringValue(cJSON_GetObjectItem(root, "url"));
        {   // dev-only knobs; absent = shipping defaults
            cJSON *y  = cJSON_GetObjectItem(root, "yield_ms");
            cJSON *pf = cJSON_GetObjectItem(root, "pause_feeds");
            ota_update_set_test_params(cJSON_IsNumber(y) ? y->valueint : 0,
                                       cJSON_IsBool(pf) ? cJSON_IsTrue(pf) : true);
        }
        char oerr[96];
        bool ok = ota_update_start(url, oerr, sizeof(oerr));
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        if (ok) {
            httpd_resp_sendstr(req, "{\"ok\":true}");
        } else {
            char body[160];
            snprintf(body, sizeof(body), "{\"ok\":false,\"error\":\"%s\"}", oerr);
            httpd_resp_sendstr(req, body);
        }
        return ESP_OK;
    } else if (action && strcmp(action, "upload_cursors") == 0) {
        /* Read, and optionally set, how many device-log records each upload
         * has sent: {"action":"upload_cursors"} reads; add any of "qrz",
         * "eqsl", "lotw", "cloudlog" (a count, clamped to the log) to set.
         * There was no way to see or put these back; the bench test of QSO
         * log rotation (2026-11-13) needed both, and so does support - lower
         * one and the next upload re-sends the records above it. Set values
         * are flushed before the reply. */
        uint32_t c[4];
        settings_get_upload_cursors(&c[0], &c[1], &c[2], &c[3]);
        static const char *const nm[4] = { "qrz", "eqsl", "lotw", "cloudlog" };
        uint32_t n = (uint32_t)adif_log_count();
        bool changed = false;
        for (int i = 0; i < 4; i++) {
            cJSON *v = cJSON_GetObjectItem(root, nm[i]);
            if (!cJSON_IsNumber(v) || v->valuedouble < 0) continue;
            uint32_t want = (uint32_t)v->valuedouble;
            if (want > n) want = n;
            if (i == 0) settings_set_qrz_uploaded_n(want);
            if (i == 1) settings_set_eqsl_uploaded_n(want);
            if (i == 2) settings_set_lotw_uploaded_n(want);
            if (i == 3) settings_set_cloudlog_uploaded_n(want);
            ESP_LOGW(TAG, "upload cursor %s set %lu -> %lu over the API", nm[i],
                     (unsigned long)c[i], (unsigned long)want);
            c[i] = want;
            changed = true;
        }
        if (changed) settings_flush();
        cJSON_Delete(root);
        char body[200];
        snprintf(body, sizeof body,
                 "{\"ok\":true,\"qso_count\":%lu,\"qso_archived\":%d,\"qrz\":%lu,\"eqsl\":%lu,\"lotw\":%lu,\"cloudlog\":%lu}",
                 (unsigned long)n, adif_log_archived_count(), (unsigned long)c[0], (unsigned long)c[1],
                 (unsigned long)c[2], (unsigned long)c[3]);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "reboot") == 0) {
        /* Randy N4OPI, 2026-09-22: "is there a way to reboot the Tab5 from the
         * Web UI? The only means I see is when the next version comes out."
         * Exactly ota_reboot's body, without needing an update to be pending -
         * he runs the station from another room and had no way to do this. */
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true,\"note\":\"rebooting\"}");
        vTaskDelay(pdMS_TO_TICKS(250));
        esp_restart();
    } else if (action && strcmp(action, "ota_reboot") == 0) {
        // Separate from ota_install on purpose: the operator decides WHEN the
        // radio gets interrupted, and the page warns about the QMX first.
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true}");
        vTaskDelay(pdMS_TO_TICKS(250));
        esp_restart();
    } else if (action && strcmp(action, "band_stub") == 0) {
        /* BAND-LIST TEST STUB - KEPT, not temp (see cat.c). RAM only,
         * cleared by a reboot. Pretends
         * the radio reports a SHORT band list, so the band-filtering fix can
         * be seen working on a bench whose QMX+ reports all 12 bands.
         *   {"action":"band_stub","names":"160,80,60,40,30,20"}
         *   {"action":"band_stub"}                      <- clears it */
        const char *names = cJSON_GetStringValue(cJSON_GetObjectItem(root, "names"));
        int n = cat_band_stub_set(names);
        cJSON_Delete(root);
        char buf[96];
        snprintf(buf, sizeof(buf), "{\"ok\":true,\"stubbed\":%d}", n);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, buf);
        return ESP_OK;
    } else if (action && strcmp(action, "stack_hwm") == 0) {
        /* TEMP INSTRUMENT 2026-10-04 - dev only, on demand, costs nothing.
         *
         * httpd + ws_push_task cost 21.6-23.1 KB of the DMA-capable pool
         * (34bd189, measured over three boots), of which the two task stacks
         * are WEB_HTTPD_STACK_SIZE + WEB_WS_PUSH_STACK_SIZE (webserver.h).
         * ⚠ That used to read "14336 B ... 10240 here and 4096 for
         * ws_push_task" - hardcoded in prose, and both numbers changed on
         * 2026-10-10. Name the constants, never restate their values here.
         *
         * This handler RUNS ON THE httpd TASK, so uxTaskGetStackHighWaterMark
         * (NULL) is exactly the figure wanted - no task-walk, no interrupts
         * off, no cyan blink. Exercise the UI first (the file browser and a
         * big response are the deep paths), then ask.
         *
         * ⛔ Headroom is a WATERMARK: it only reports paths already taken. A
         * big number here does not license a cut until the deep paths have
         * actually run in that session. */
        cJSON_Delete(root);
        unsigned httpd_free = (unsigned)(uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t));
        unsigned ws_free    = webserver_ws_push_stack_headroom();
        /* Report the REAL configured size. These were hardcoded 10240 literals
         * while config.stack_size was raised to 14336, so the instrument would
         * have kept reporting the old size and the headroom percentage would
         * have been wrong in the one place anyone looks. */
        ESP_LOGW(TAG, "STACK HWM: httpd task %u B free of %u B configured; "
                      "ws_push %u B free of %u B",
                 httpd_free, (unsigned)WEB_HTTPD_STACK_SIZE,
                 ws_free, (unsigned)WEB_WS_PUSH_STACK_SIZE);
        char buf[160];
        snprintf(buf, sizeof(buf),
                 "{\"ok\":true,\"httpd_free\":%u,\"httpd_size\":%u,"
                 "\"ws_push_free\":%u,\"ws_push_size\":%u}",
                 httpd_free, (unsigned)WEB_HTTPD_STACK_SIZE,
                 ws_free, (unsigned)WEB_WS_PUSH_STACK_SIZE);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, buf);
        return ESP_OK;
    } else if (action && strcmp(action, "dma_owners") == 0) {
        // TEMP INSTRUMENT (#283) - dev only. Names the task holding the
        // MALLOC_CAP_DMA bytes. ⛔ Walks the heap with interrupts off, so it is
        // ON DEMAND ONLY and may cost a one-frame cyan blink (see #281).
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true,\"note\":\"see the serial log\"}");
        dma_owners_report();
        return ESP_OK;
    } else if (action && strcmp(action, "gnss_mbus") == 0) {
        /* Module GPS v2.1 on the M-Bus (GPIO38, DIP switch 6). Applied live AND
         * stored, so it
         * survives a reboot without one being needed to turn it on:
         *   {"action":"gnss_mbus","on":true}
         * Starting is refused if PORT.A already owns the one GNSS instance -
         * the driver says so in the log and the reply carries the result. */
        /* ⭐ TEMPORARY, 2026-10-08: optional "gpio" and "baud" so the DIP
         * positions and 9600/115200 can be swept from here instead of one
         * flash per attempt. Neither is stored - only the on/off flag is -
         * so a reboot returns to the compiled-in GPIO2 @ 115200. Remove both
         * with the instrument in unit_gps.c once the receiver is known good.
         *   {"action":"gnss_mbus","on":true,"gpio":38,"baud":9600} */
        cJSON *jo = cJSON_GetObjectItem(root, "on");
        cJSON *jg = cJSON_GetObjectItem(root, "gpio");
        cJSON *jb = cJSON_GetObjectItem(root, "baud");
        bool on = (jo && (cJSON_IsTrue(jo) || (cJSON_IsNumber(jo) && jo->valueint)));
        int  gpio = (jg && cJSON_IsNumber(jg)) ? jg->valueint : UNIT_GPS_MBUS_RX_GPIO;
        int  baud = (jb && cJSON_IsNumber(jb)) ? jb->valueint : 0;
        bool ok = true;
        if (on) {
            /* Restarting on a different pin or rate has to stop first: the
             * driver refuses a second start rather than silently rebinding,
             * which would leave a sweep reporting success on the old pin. */
            if (unit_gps_running() &&
                (gpio != unit_gps_rx_gpio() ||
                 (baud > 0 && baud != unit_gps_baud()))) {
                unit_gps_stop();
            }
            ok = unit_gps_start_on_baud(gpio, baud);
        } else {
            unit_gps_stop();
        }
        if (ok) settings_set_gnss_mbus_en(on);
        char buf[160];
        snprintf(buf, sizeof(buf),
                 "{\"ok\":%s,\"gnss_mbus\":%s,\"rx_gpio\":%d,\"baud\":%d}",
                 ok ? "true" : "false", (ok && on) ? "true" : "false",
                 unit_gps_rx_gpio(), unit_gps_baud());
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, buf);
        return ESP_OK;
    } else if (action && strcmp(action, "gfx_exp") == 0) {
        // TEMP (#285) dev only: choose where the LVGL draw buffers live and how
        // tall each strip is, then reboot so display_init() picks it up. Stored
        // in its own tiny NVS namespace rather than in settings.c, because this
        // is an experiment and does not deserve a dirty bit or a config-export
        // field. See the long comment in display.c.
        //   {"action":"gfx_exp","internal":true,"lines":16}
        cJSON *ji = cJSON_GetObjectItem(root, "internal");
        cJSON *jl = cJSON_GetObjectItem(root, "lines");
        uint8_t internal = (ji && (cJSON_IsTrue(ji) || ji->valueint)) ? 1 : 0;
        int     lines    = (jl && cJSON_IsNumber(jl)) ? jl->valueint : 36;
        if (lines < 4)  lines = 4;
        if (lines > 64) lines = 64;
        nvs_handle_t h;
        esp_err_t err = nvs_open("devgfx", NVS_READWRITE, &h);
        if (err == ESP_OK) {
            nvs_set_u8(h, "internal", internal);
            nvs_set_u8(h, "lines", (uint8_t)lines);
            err = nvs_commit(h);
            nvs_close(h);
        }
        char buf[160];
        snprintf(buf, sizeof(buf),
                 "{\"ok\":%s,\"internal\":%s,\"lines\":%d,\"note\":\"rebooting\"}",
                 err == ESP_OK ? "true" : "false",
                 internal ? "true" : "false", lines);
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, buf);
        if (err == ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(250));
            esp_restart();
        }
        return ESP_OK;
    } else if (action && strcmp(action, "slotcap") == 0) {
        /* Arm/disarm the decoder-input slot recorder (M1 corpus).
           {"action":"slotcap","on":true} then poll GET /api/slot.json and
           fetch GET /api/slot.wav whenever `seq` changes.
           tools/js8_corpus.py does exactly that. Omitting "on" just reads. */
        cJSON *on = cJSON_GetObjectItem(root, "on");
        if (cJSON_IsBool(on)) ft8_slotcap_set_enabled(cJSON_IsTrue(on));
        uint32_t n = 0, seq = 0; int64_t sec = 0; int peak = 0; float fpeak = 0;
        const char *proto = "";
        ft8_slotcap_data(&n, &sec, &peak, &proto, &seq, &fpeak);
        cJSON_Delete(root);
        char body[192];
        snprintf(body, sizeof(body),
                 "{\"ok\":true,\"armed\":%s,\"seq\":%lu,\"samples\":%lu,"
                 "\"slot_utc\":%lld,\"peak\":%d,\"peak_float\":%.3f,"
                 "\"proto\":\"%s\",\"rate\":12000,\"normalised\":true}",
                 ft8_slotcap_enabled() ? "true" : "false",
                 (unsigned long)seq, (unsigned long)n, (long long)sec, peak,
                 (double)fpeak, proto ? proto : "");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "places_preload") == 0) {
        /* F12: store the places around a grid on the card, for use with no
         * internet. {"action":"places_preload","grid":"JO65"}; the answer
         * lists the grids already stored. Nothing here keys the radio. */
        const char *g = cJSON_GetStringValue(cJSON_GetObjectItem(root, "grid"));
        const char *why = g ? places_preload(g) : NULL;
        char areas[200];
        places_areas(areas, sizeof areas);
        char body[320];
        snprintf(body, sizeof body, "{\"ok\":%s,\"started\":%s,\"busy\":%s,\"error\":\"%s\",\"stored\":\"%s\"}",
                 (!g || !why) ? "true" : "false", (g && !why) ? "true" : "false",
                 places_busy() ? "true" : "false", why ? why : "", areas);
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "rx_rec") == 0) {
        /* F17: record the demodulated RX audio to the card (WAV, 12 kHz mono).
         *   {"action":"rx_rec","on":true}   start     {"on":false} stop
         *   {"action":"rx_rec"}             status only
         * Receive only; nothing here keys the radio. dropped and
         * max_write_ms are the card-write measurement (P3). */
        cJSON *on = cJSON_GetObjectItem(root, "on");
        bool ok = true;
        if (cJSON_IsBool(on)) { if (cJSON_IsTrue(on)) ok = rx_rec_start(); else rx_rec_stop(); }
        cJSON_Delete(root);
        rx_rec_status_t st;
        rx_rec_status(&st);
        char body[256];
        snprintf(body, sizeof body,
                 "{\"ok\":%s,\"on\":%s,\"seconds\":%lu,\"bytes\":%lu,\"dropped\":%lu,"
                 "\"max_write_ms\":%lu,\"ring_peak\":%lu,\"file\":\"%s\"}",
                 ok ? "true" : "false", st.on ? "true" : "false", (unsigned long)st.seconds,
                 (unsigned long)st.bytes, (unsigned long)st.dropped, (unsigned long)st.max_write_ms,
                 (unsigned long)st.max_fill, st.name);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "rxcap") == 0) {
        /* Record what the codec is actually PLAYING, so the artefact can be
           looked at instead of inferred from counters (2026-09-06). One shot:
           {"action":"rxcap","seconds":20} then GET /api/rxaudio.wav */
        cJSON *sec = cJSON_GetObjectItem(root, "seconds");
        bool ok = rx_audio_cap_start(cJSON_IsNumber(sec) ? sec->valueint : 20);
        uint32_t n=0, cap=0; bool run=false;
        rx_audio_cap_status(&n, &cap, &run);
        cJSON_Delete(root);
        char body[128];
        snprintf(body, sizeof(body),
                 "{\"ok\":%s,\"recording\":%s,\"samples\":%lu,\"capacity\":%lu,\"rate\":%d}",
                 ok ? "true" : "false", run ? "true" : "false",
                 (unsigned long)n, (unsigned long)cap, DSP_SAMPLE_RATE_HZ);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "rtty") == 0) {
        /* RTTY receive, R005/R006 (TODO-RTTY.md). Nothing here keys ("call"
         * only names the station; rtty_send keys).
         *   {"action":"rtty","on":true,"offset_hz":1423,"reverse":false,
         *    "baud":45.45,"shift":170,"afc":true,"squelch":true}
         *   {"action":"rtty"}             -> status + the last decoded text
         * offset_hz is the tone centre as it sounds in USB audio, i.e. its RF
         * offset from the dial. Omitted fields keep their current value. */
        rtty_rx_cfg_t c;
        rtty_rx_get_cfg(&c);
        bool touched = false;
        cJSON *j;
        if (cJSON_IsBool(j = cJSON_GetObjectItem(root, "on")))        { c.on = cJSON_IsTrue(j); touched = true; }
        if (cJSON_IsNumber(j = cJSON_GetObjectItem(root, "offset_hz"))) { c.offset_hz = j->valueint; touched = true; }
        if (cJSON_IsBool(j = cJSON_GetObjectItem(root, "reverse")))   { c.reverse = cJSON_IsTrue(j); touched = true; }
        /* A fixed speed or shift is a choice: it turns R028's auto off, the
         * same as on the Tab5 picker. "auto":true turns it back on. */
        if (cJSON_IsNumber(j = cJSON_GetObjectItem(root, "baud")))    { c.baud = (float)j->valuedouble; c.auto_mode = false; touched = true; }
        if (cJSON_IsNumber(j = cJSON_GetObjectItem(root, "shift")))   { c.shift_hz = (float)j->valuedouble; c.auto_mode = false; touched = true; }
        if (cJSON_IsBool(j = cJSON_GetObjectItem(root, "auto")))      { c.auto_mode = cJSON_IsTrue(j); touched = true; }
        /* development: "observe":true runs the estimator without applying;
         * "iqcap":10 records the decoder's input -> GET /api/rxaudio.wav?rtty=1 */
        if (cJSON_IsBool(j = cJSON_GetObjectItem(root, "observe")))   rtty_rx_set_observe(cJSON_IsTrue(j));
        if (cJSON_IsNumber(j = cJSON_GetObjectItem(root, "iqcap")))   rtty_rx_iqcap_start((float)j->valuedouble);
        if (cJSON_IsBool(j = cJSON_GetObjectItem(root, "afc")))       { c.afc = cJSON_IsTrue(j); touched = true; }
        if (cJSON_IsBool(j = cJSON_GetObjectItem(root, "squelch")))   { c.squelch = cJSON_IsTrue(j); touched = true; }
        /* "oliv": the Olivia tones/bandwidth, the Tab5 picker's index. */
        if (cJSON_IsNumber(j = cJSON_GetObjectItem(root, "oliv")) &&
            j->valueint >= 0 && j->valueint < olivia_nmodes)
            olivia_mode_set_index(j->valueint);
        /* F37: "psk63":true|false picks 62.5 or 31.25 Bd on the PSK page; the Tab5's 31/63 button. */
        if (cJSON_IsBool(j = cJSON_GetObjectItem(root, "psk63")) && !psk31_tx_keyed()) psk31_mode_set_63(cJSON_IsTrue(j));
        if (touched) rtty_rx_apply(&c);
        rtty_rx_service();   /* RTTY can run with only the web page open - see rtty_rx.h */
        /* "tune_hz": the web page's click on the waterfall - the SAME function
         * as a Tab5 tap (dial to put it at 1500 Hz audio, decoder on it). */
        if (cJSON_IsNumber(j = cJSON_GetObjectItem(root, "tune_hz")) && j->valuedouble > 0)
            rtty_screen_view_tap_hz((uint32_t)j->valuedouble);
        /* "mark_hz": the web keypad on the RTTY page - the typed number is the
         * mark, as on the Tab5 keypad. */
        if (cJSON_IsNumber(j = cJSON_GetObjectItem(root, "mark_hz")) && j->valuedouble > 0)
            rtty_screen_view_tune_mark_hz((uint32_t)j->valuedouble);
        /* "clear":true - the web page's Clear. Empties the shared text ring;
         * the Tab5 grid follows rtty_rx_text_clear_gen(). */
        if (cJSON_IsTrue(cJSON_GetObjectItem(root, "clear"))) rtty_rx_text_clear();
        /* "call": the station being worked ({CALL}, "To:"), shared with the
         * Tab5 - a click on a callsign in the web text or one typed. "" clears.
         * Not a callsign shape -> "call_error", nothing changed. */
        bool call_bad = false;
        if (cJSON_IsString(j = cJSON_GetObjectItem(root, "call")))
            call_bad = !rtty_tx_set_call(j->valuestring);
        /* Text stream for the web page: "rx_cur"/"tx_cur" are the counts it
         * has read so far; the reply carries what came after each, so the
         * page can show sent text in red where it went, as the Tab5 does.
         * Without them the reply starts both cursors at "now". */
        uint32_t rx_cur = rtty_rx_text_count(), tx_cur = rtty_tx_text_count();
        bool want_rx = cJSON_IsNumber(j = cJSON_GetObjectItem(root, "rx_cur"));
        if (want_rx) rx_cur = (uint32_t)j->valuedouble;
        bool want_tx = cJSON_IsNumber(j = cJSON_GetObjectItem(root, "tx_cur"));
        if (want_tx) tx_cur = (uint32_t)j->valuedouble;
        cJSON_Delete(root);
        static EXT_RAM_BSS_ATTR char rx_new[1025], tx_new[513];
        size_t rn = want_rx ? rtty_rx_text_read(&rx_cur, rx_new, sizeof rx_new - 1) : 0;
        size_t tn = want_tx ? rtty_tx_text_read(&tx_cur, tx_new, sizeof tx_new - 1) : 0;
        rx_new[rn] = 0; tx_new[tn] = 0;
        rtty_rx_status_t st;
        rtty_rx_status(&st);
        static EXT_RAM_BSS_ATTR char text[513];
        rtty_rx_text_tail(text, sizeof(text));
        cJSON *o = cJSON_CreateObject();
        cJSON_AddBoolToObject(o, "on", st.cfg.on);
        cJSON_AddNumberToObject(o, "offset_hz", st.cfg.offset_hz);
        cJSON_AddBoolToObject(o, "reverse", st.cfg.reverse);
        /* Which page this is: the web panel shows the same controls as the
         * Tab5's (apply_variant in rtty_screen_view.c). */
        cJSON_AddStringToObject(o, "var", rtty_variant() == RTTY_VAR_PSK31 ? "psk31" :
                                          rtty_variant() == RTTY_VAR_OLIVIA ? "olivia" : "rtty");
        if (rtty_variant() == RTTY_VAR_OLIVIA) {
            cJSON_AddNumberToObject(o, "oliv", olivia_mode_index());
            cJSON *ms = cJSON_AddArrayToObject(o, "oliv_modes");
            for (int i = 0; i < olivia_nmodes; i++) {
                char m[16];
                snprintf(m, sizeof m, "%d/%d", olivia_modes[i].tones, olivia_modes[i].bw);
                cJSON_AddItemToArray(ms, cJSON_CreateString(m));
            }
        }
        cJSON_AddNumberToObject(o, "baud", (int)(st.cfg.baud * 100.0f + 0.5f) / 100.0);
        cJSON_AddNumberToObject(o, "shift", (int)st.cfg.shift_hz);
        cJSON_AddBoolToObject(o, "afc", st.cfg.afc);
        cJSON_AddBoolToObject(o, "squelch", st.cfg.squelch);
        cJSON_AddBoolToObject(o, "auto", st.cfg.auto_mode);
        cJSON_AddBoolToObject(o, "psk", rtty_variant() == RTTY_VAR_PSK31);   /* F37 */
        cJSON_AddBoolToObject(o, "psk63", psk31_mode_is_63());
        if (st.auto_run) {   /* R028 estimator internals - development */
            cJSON *d = cJSON_AddObjectToObject(o, "auto_dbg");
            cJSON_AddBoolToObject(d, "shift_ok", st.auto_shift_ok);
            cJSON_AddNumberToObject(d, "shift", (int)st.auto_shift);
            cJSON_AddNumberToObject(d, "pair_db", (int)(st.auto_pair_db * 10.0f) / 10.0);
            cJSON_AddNumberToObject(d, "pair_centre", (int)st.auto_pair_centre);
            cJSON_AddNumberToObject(d, "runs", st.auto_runs);
            cJSON_AddBoolToObject(d, "baud_ok", st.auto_baud_ok);
            for (int p = 0; p < 2; p++) {   /* run lengths, 1 ms bins: [ms, count] pairs, non-zero only */
                cJSON *h = cJSON_AddArrayToObject(d, p ? "hist_high" : "hist_low");
                for (int k = 0; k < 64; k++)
                    if (st.auto_hist[p][k]) {
                        cJSON *pr = cJSON_CreateArray();
                        cJSON_AddItemToArray(pr, cJSON_CreateNumber(k));
                        cJSON_AddItemToArray(pr, cJSON_CreateNumber(st.auto_hist[p][k]));
                        cJSON_AddItemToArray(h, pr);
                    }
            }
            cJSON *sc = cJSON_AddArrayToObject(d, "scores");
            for (int k = 0; k < 4; k++) cJSON_AddItemToArray(sc, cJSON_CreateNumber((int)(st.auto_score[k] * 100.0f) / 100.0));
        }
        if (st.auto_ok) {   /* what the estimator hears now (R028) */
            cJSON *a = cJSON_AddObjectToObject(o, "heard");
            cJSON_AddNumberToObject(a, "baud", (int)(st.auto_baud * 100.0f + 0.5f) / 100.0);
            cJSON_AddNumberToObject(a, "shift", (int)st.auto_shift);
            cJSON_AddBoolToObject(a, "reverse", st.auto_reverse);
        }
        cJSON_AddNumberToObject(o, "fs_hz", st.fs_hz);
        cJSON_AddNumberToObject(o, "sig_lvl", (int)(st.sig_lvl * 100.0f + 0.5f) / 100.0);
        cJSON_AddBoolToObject(o, "present", st.present);
        cJSON_AddNumberToObject(o, "afc_hz", (int)(st.afc_hz * 10.0f) / 10.0);
        cJSON_AddNumberToObject(o, "chars", st.chars);
        cJSON_AddNumberToObject(o, "acq_jumps", st.acq_jumps);
        {   /* development: the decoder's counters since its last restart */
            cJSON *dm = cJSON_AddObjectToObject(o, "dem");
            cJSON_AddNumberToObject(dm, "chars", st.dem_chars);
            cJSON_AddNumberToObject(dm, "framing", st.dem_framing);
            cJSON_AddNumberToObject(dm, "false_start", st.dem_false_start);
            cJSON_AddNumberToObject(dm, "unlock", st.dem_unlock);
            cJSON_AddNumberToObject(dm, "grid", st.dem_grid);
            uint32_t iqn = 0; float iqfs = 0; bool iqr = false;
            rtty_rx_iqcap_data(&iqn, &iqfs, &iqr);
            cJSON_AddNumberToObject(dm, "iq_pairs", iqn);
            cJSON_AddBoolToObject(dm, "iq_recording", iqr);
        }
        cJSON_AddStringToObject(o, "text", text);
        cJSON_AddNumberToObject(o, "rx_cur", rx_cur);
        cJSON_AddNumberToObject(o, "tx_cur", tx_cur);
        if (rn) cJSON_AddStringToObject(o, "rx_new", rx_new);
        if (tn) cJSON_AddStringToObject(o, "tx_new", tx_new);
        cJSON_AddNumberToObject(o, "clear_gen", rtty_rx_text_clear_gen());
        {
            char call[16];
            rtty_tx_get_call(call, sizeof call);
            cJSON_AddStringToObject(o, "call", call);
            if (call_bad) cJSON_AddStringToObject(o, "call_error", "not a callsign");
            /* R030: what the Tab5's QSO card shows, for the same station only
             * (the snapshot lags a pick by one 200 ms tick). */
            rtty_log_heard_t hs;
            rtty_log_get_heard(&hs);
            if (call[0] && !strcmp(hs.call, call)) {
                cJSON *q = cJSON_AddObjectToObject(o, "qso");
                cJSON_AddBoolToObject(q, "heard", hs.heard);
                cJSON_AddStringToObject(q, "rst", hs.rst);
                cJSON_AddStringToObject(q, "exch", hs.exch);
                cJSON_AddBoolToObject(q, "to_me", hs.to_me);
                cJSON_AddBoolToObject(q, "dupe", hs.dupe);
                cJSON_AddBoolToObject(q, "worked", hs.worked);
            }
            settings_rtty_contest_t ct;
            settings_get_rtty_contest(&ct);
            char sent[16];
            rtty_log_sent_exch(sent, sizeof sent);
            cJSON *c = cJSON_AddObjectToObject(o, "contest");
            cJSON_AddBoolToObject(c, "on", ct.on);
            cJSON_AddStringToObject(c, "name", ct.name);
            cJSON_AddStringToObject(c, "exch", ct.exch);
            cJSON_AddNumberToObject(c, "next", ct.serial_next);
            cJSON_AddStringToObject(c, "sent", sent);
        }
        rtty_tx_status_t ts;
        rtty_tx_status(&ts);
        cJSON *tx = cJSON_AddObjectToObject(o, "tx");
        cJSON_AddBoolToObject(tx, "keyed", ts.keyed);
        cJSON_AddNumberToObject(tx, "queued", ts.queued);
        cJSON_AddNumberToObject(tx, "sent", ts.sent);
        cJSON_AddNumberToObject(tx, "centre_hz", ts.centre_hz);
        cJSON_AddNumberToObject(tx, "seconds", ts.seconds);
        cJSON_AddStringToObject(tx, "echo", ts.echo);
        cJSON_AddStringToObject(tx, "error", ts.err);
        char *body = cJSON_PrintUnformatted(o);
        cJSON_Delete(o);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body ? body : "{\"ok\":false}");
        free(body);
        return ESP_OK;
    } else if (action && strcmp(action, "cw_clear") == 0) {
        /* Wipe the decoded-CW window (Bryan N0LUF, 2026-10-16: "it might be
         * cool for a click inside the decoder area of the screen to clear the
         * buffer... With so many lines of wrapping text it sometimes gets a
         * bit too busy and hard to quickly find where the cyan and green
         * boundary of fresh decode is").
         *
         * ⛔ Clears the DECODER, not a copy in the page, so the Tab5's own
         * strip clears with it. Two surfaces drawing one line is the whole
         * point of cw_decode.c owning it; a browser-side wipe would have made
         * them disagree until the next pass.
         *
         * It does NOT touch the microSD transcript - what was received is
         * still on the card. Only the window is wiped. */
        cw_decode_clear();
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true}");
        cJSON_Delete(root);   /* every early return owns root - 2026-11-11 sweep */
        return ESP_OK;
    } else if (action && strcmp(action, "web_audio") == 0) {
        /* Start/stop demodulated audio on the WebSocket (Sam W7STF).
         *   {"action":"web_audio","on":true}
         *
         * ⛔ HTTP AND NOT A WS TEXT MESSAGE, which is what
         * docs/web-audio-feasibility.md specifies. The /ws handler registers
         * handle_ws_control_frames = false and never calls
         * httpd_ws_recv_frame() - it captures the fd on the handshake and
         * returns so the single httpd worker is free. Nothing the browser
         * sends on that socket is ever read, so {"audio":1} over the socket
         * would have been silently ignored.
         *
         * Not persisted, and the WS session's end clears it: a closed tab must
         * not leave the chain running. */
        cJSON *jon = cJSON_GetObjectItem(root, "on");
        if (jon && cJSON_IsBool(jon)) rx_audio_web_set_enabled(cJSON_IsTrue(jon));
        char body[160];
        snprintf(body, sizeof(body),
                 "{\"ok\":true,\"on\":%s,\"rate\":%d,\"dropped\":%lu,"
                 "\"speaker\":%s}",
                 rx_audio_web_is_enabled() ? "true" : "false",
                 RX_AUDIO_WEB_RATE_HZ,
                 (unsigned long)rx_audio_web_dropped(),
                 rx_audio_is_enabled() ? "true" : "false");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        cJSON_Delete(root);   /* every early return owns root - 2026-11-11 sweep */
        return ESP_OK;
    } else if (action && strcmp(action, "rxaudio") == 0) {
        // Live AGC/clip tuning for rx_audio.c - RAM only, not persisted.
        // Added 2026-09-04 so chasing "clicking on stronger signals" doesn't
        // need a rebuild+reflash+QMX-power-cycle per guess. Any field present
        // in the body is applied; the response always reports every current
        // value plus the clip count SINCE THE LAST CALL (reading it resets
        // it - see rx_audio_take_clip_count()), so repeated calls with no
        // body are a free "how much is it clipping right now" poll.
        //   {"action":"rxaudio"}                          - just read
        //   {"action":"rxaudio","agc_gain_max":60}         - lower the ceiling
        //   {"action":"rxaudio","out_clamp":12000}         - clip earlier/softer
        cJSON *jc;
        if ((jc = cJSON_GetObjectItem(root, "out_clamp"))    && cJSON_IsNumber(jc)) rx_audio_set_out_clamp((float)jc->valuedouble);
        if ((jc = cJSON_GetObjectItem(root, "agc_target"))   && cJSON_IsNumber(jc)) rx_audio_set_agc_target((float)jc->valuedouble);
        if ((jc = cJSON_GetObjectItem(root, "agc_attack"))   && cJSON_IsNumber(jc)) rx_audio_set_agc_attack((float)jc->valuedouble);
        if ((jc = cJSON_GetObjectItem(root, "agc_release"))  && cJSON_IsNumber(jc)) rx_audio_set_agc_release((float)jc->valuedouble);
        if ((jc = cJSON_GetObjectItem(root, "agc_gain_max")) && cJSON_IsNumber(jc)) rx_audio_set_agc_gain_max((float)jc->valuedouble);
        // Panoramic CW (2026-09-20) - {"binaural":true} - splits the CW
        // filter's own width in half at the tuned pitch, pans each half hard
        // L/R. CW/CW-R only, plain mono in every other mode regardless.
        if ((jc = cJSON_GetObjectItem(root, "binaural")) && cJSON_IsBool(jc)) rx_audio_set_binaural_enabled(cJSON_IsTrue(jc));
        if ((jc = cJSON_GetObjectItem(root, "pan_blend")) && cJSON_IsNumber(jc)) rx_audio_set_pan_blend((float)jc->valuedouble);
        if ((jc = cJSON_GetObjectItem(root, "pan_overlap")) && cJSON_IsNumber(jc)) rx_audio_set_pan_overlap((float)jc->valuedouble);
        if ((jc = cJSON_GetObjectItem(root, "pan_width")) && cJSON_IsNumber(jc)) rx_audio_set_pan_width((float)jc->valuedouble);
        rx_audio_tuning_t t;
        rx_audio_get_tuning(&t);
        uint32_t clips = rx_audio_take_clip_count();
        rx_audio_diag_t diag;
        rx_audio_take_diag(&diag);
        cJSON_Delete(root);
        cJSON *resp = cJSON_CreateObject();
        cJSON_AddBoolToObject(resp, "ok", true);
        cJSON_AddNumberToObject(resp, "out_clamp",    t.out_clamp);
        cJSON_AddNumberToObject(resp, "agc_target",   t.agc_target);
        cJSON_AddNumberToObject(resp, "agc_attack",   t.agc_attack);
        cJSON_AddNumberToObject(resp, "agc_release",  t.agc_release);
        cJSON_AddNumberToObject(resp, "agc_gain_max", t.agc_gain_max);
        cJSON_AddBoolToObject(resp,   "binaural",     rx_audio_get_binaural_enabled());
        cJSON_AddNumberToObject(resp, "pan_blend",    rx_audio_get_pan_blend());
        cJSON_AddNumberToObject(resp, "pan_overlap",  rx_audio_get_pan_overlap());
        cJSON_AddNumberToObject(resp, "pan_width",    rx_audio_get_pan_width());
        cJSON_AddNumberToObject(resp, "clips_since_last_read", (double)clips);
        /* T21 - the resampler increment as ppm from nominal, which is what
           sets playback pitch. min/max span the time since the LAST call,
           so polling every few seconds still catches a wander between
           polls instead of aliasing past it. */
        cJSON_AddNumberToObject(resp, "resample_ppm",     (double)diag.resample_ppm);
        cJSON_AddNumberToObject(resp, "resample_ppm_min", (double)diag.resample_ppm_min);
        cJSON_AddNumberToObject(resp, "resample_ppm_max", (double)diag.resample_ppm_max);
        cJSON_AddNumberToObject(resp, "resample_railed",  (double)diag.resample_railed);
        /* T80: a railed loop that RECOVERED looks identical to one that never
         * railed unless the re-lock says so. These two are how that is told. */
        cJSON_AddNumberToObject(resp, "rate_win_refused", (double)diag.rate_win_refused);
        cJSON_AddNumberToObject(resp, "rate_relocked",    (double)diag.rate_relocked);
        // frame_us_* excludes the I2S write on purpose - compare against
        // ~21333 (DSP_FFT_SIZE/DSP_SAMPLE_RATE_HZ) to see if the math itself
        // is keeping up. read_timeouts>0 means the forward ring is starved -
        // silence/clicks regardless of any AGC setting, since there is
        // nothing for those to act on.
        cJSON_AddNumberToObject(resp, "frame_us_avg",  diag.frame_us_avg);
        cJSON_AddNumberToObject(resp, "frame_us_max",  diag.frame_us_max);
        cJSON_AddNumberToObject(resp, "frame_count",   diag.frame_count);
        cJSON_AddNumberToObject(resp, "read_timeouts", diag.read_timeouts);
        cJSON_AddNumberToObject(resp, "read_us_avg",   diag.read_us_avg);
        cJSON_AddNumberToObject(resp, "read_us_max",   diag.read_us_max);
        cJSON_AddNumberToObject(resp, "write_us_avg",  diag.write_us_avg);
        cJSON_AddNumberToObject(resp, "write_us_max",  diag.write_us_max);
        char *out = cJSON_PrintUnformatted(resp);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, out ? out : "{\"ok\":false}");
        if (out) cJSON_free(out);
        cJSON_Delete(resp);
        return ESP_OK;
    } else if (action && strcmp(action, "mic_probe") == 0) {
        /* ⛔ DEV ONLY, AND IT REBOOTS TWICE. Arms the one-shot ES7210 channel
         * probe and restarts into it; the probe restarts again when it is
         * done. The QMX is wedged by both reboots (#74) and needs a power
         * cycle afterwards.
         *
         * It exists because GitHub #17 turns on a question nobody can answer
         * from the documentation: Tony reports the 3.5 mm socket is a 4-pole
         * headset jack with the mic on the nearest ring, M5Stack's own page
         * calls it a headphone jack and publishes no schematic, and a
         * previous answer that GUESSED went out publicly and was wrong. Feed
         * a tone into the mic ring, run this, and read the four per-channel
         * RMS figures out of the serial log.
         *
         * See util/mic_probe.h for why it cannot be done without a reboot. */
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req,
            "{\"ok\":true,\"note\":\"rebooting into the ES7210 probe; it reboots "
            "again when done. Read the four per-channel RMS lines in the serial "
            "log. The QMX will need a power cycle.\"}");
        mic_probe_request();      /* does not return */
        return ESP_OK;
    } else if (action && strcmp(action, "webradio_play") == 0) {
        /* ⭐ DEV: play a URL WITHOUT THE DIRECTORY.
         *
         * The decode measurement needs a stream, and until now the only way
         * to start one was to tap a station on the glass - so a transient
         * radio-browser.info failure blocked a bench measurement that has
         * nothing to do with the directory. That happened on field
         * 2026-11-01 ("Directory unreachable", a TLS reset, while the same
         * host answered the PC in 128 ms). It also means a stream can be
         * repeated EXACTLY, which comparing two decoder arms needs.
         *
         * {"action":"webradio_play","url":"http://...","name":"..."}
         * {"action":"webradio_stop"}
         *
         * No guard beyond a URL: this touches no transmit path, only the
         * speaker, and it is already reachable from the drawer. */
        const cJSON *ju = cJSON_GetObjectItem(root, "url");
        const cJSON *jn = cJSON_GetObjectItem(root, "name");
        if (!cJSON_IsString(ju) || !ju->valuestring[0]) {
            cJSON_Delete(root);
            httpd_resp_set_status(req, "400 Bad Request");
            httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"url is required\"}");
            return ESP_OK;
        }
        ESP_LOGW(TAG, "webradio: play '%s' over /api/cmd", ju->valuestring);
        bool ok = webradio_play(ju->valuestring,
                                cJSON_IsString(jn) ? jn->valuestring : "dev");
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, ok ? "{\"ok\":true,\"note\":\"see the webradio loop: lines\"}"
                                   : "{\"ok\":false,\"err\":\"could not start\"}");
        return ESP_OK;
    } else if (action && strcmp(action, "webradio_stop") == 0) {
        ESP_LOGW(TAG, "webradio: stop over /api/cmd");
        webradio_stop();
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true}");
        return ESP_OK;
    } else if (action && strcmp(action, "cpu_owners") == 0) {
        // TEMP INSTRUMENT (#284) - dev only. Names the task eating a core.
        // The rotation was measured OUT as the panadapter's core-0 hog (7% ->
        // 15% idle with it removed entirely), so ~85% of that core belongs to
        // something nobody has ever measured. ⛔ Same on-demand-only rule as
        // dma_owners: it walks every task's stack inside a critical section,
        // twice, and may cost a one-frame cyan blink.
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true,\"note\":\"1 s sample - see the serial log\"}");
        cpu_owners_report();
        return ESP_OK;
    } else if (action && strcmp(action, "canvas_hide") == 0) {
        /* TEMP INSTRUMENT (#285) - dev only, and the reason it is being added
         * on 2026-09-22 is that ui_dev_canvas_hide() was written in August with
         * the whole decomposition argued out in its header comment, and then
         * NEVER WIRED TO A CALLER. It has sat unreachable ever since, which is
         * the same fault the v1.16.1 release had to fix three times over.
         *
         * {"action":"canvas_hide","mask":N} - bit0 hides the spectrum, bit1 the
         * waterfall, 0 restores both. Pair it with cpu_owners to read taskLVGL's
         * drawing cost per canvas. Delete with the #284/#285 instruments. */
        cJSON *m = cJSON_GetObjectItem(root, "mask");
        unsigned mask = m ? (unsigned)m->valueint : 0u;
        cJSON_Delete(root);
        ui_dev_canvas_hide(mask);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true,\"note\":\"canvas mask applied\"}");
        return ESP_OK;
    } else if (action && strcmp(action, "date_check") == 0) {
        // Dev only - {"action":"date_check"}: make the "Is today's date right?"
        // question appear on a bench that has WiFi (and so a verified date).
        cJSON_Delete(root);
        time_sync_dev_force_date_unverified();
        bool shown = false;
        if (display_lock(500)) {
            date_confirm_modal_show();
            display_unlock();
            shown = true;
        }
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, shown ? "{\"ok\":true}"
                                      : "{\"ok\":false,\"error\":\"display busy\"}");
        return ESP_OK;
    } else if (action && strcmp(action, "ota_reset") == 0) {
        // Dev only - clear a staged update in place so the next test run does
        // not need a reflash (and therefore a radio-wedging warm reset).
        ota_update_reset_state();
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true,\"note\":\"ota state cleared\"}");
        return ESP_OK;
    } else if (action && strcmp(action, "verify_test") == 0) {
        // Dev only - see ota_update_verify_test(). Isolates the OTA verify from
        // the download in front of it so it can be tested in seconds.
        cJSON *q = cJSON_GetObjectItem(root, "quiet");
        bool quiet = cJSON_IsBool(q) ? cJSON_IsTrue(q) : false;
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true,\"note\":\"see the serial log\"}");
        ota_update_verify_test(quiet);
        return ESP_OK;
    } else if (action && strcmp(action, "panic_test") == 0) {
        // Developer escape hatch: deliberately crash, to prove the #117 panic
        // hook actually records anything. A tolerant-but-silent mechanism is
        // worth nothing - the whole point of #117 is that a crash left NOTHING
        // on the device, and a hook that never fires would look identical to
        // the bug it fixes. So this exists to make the fix falsifiable: trigger
        // it, then read the crash record back from the NEXT boot's /api/log.
        //
        // ⚠ A panic reboot is a Tab5 warm reset, which with the radio attached
        // is the documented #74 trigger - the QMX then needs a power cycle. Run
        // this with the radio OFF. No web UI element references it.
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true,\"crashing\":true}");
        vTaskDelay(pdMS_TO_TICKS(150));   // let the reply reach the browser
        abort();
    } else if (action && strcmp(action, "cat_raw") == 0) {
        // Developer escape hatch: send one raw CAT string to the radio. The
        // reply arrives on the normal RX path and is logged in full (non-poll
        // traffic is never de-duplicated), so read it from the diagnostic log.
        //
        // Exists for menu DISCOVERY: the QMX's MM command can Get, Set or Query
        // any configuration item by path, which means the exact menu tokens can
        // be ASKED FOR rather than guessed - and CLAUDE.md records that guessing
        // MM tokens has burned real time before.
        const char *c = cJSON_GetStringValue(cJSON_GetObjectItem(root, "cmd"));
        if (!c || !c[0]) {
            cJSON_Delete(root);
            httpd_resp_set_status(req, "400 Bad Request");
            httpd_resp_sendstr(req, "{\"error\":\"needs cmd\"}");
            return ESP_OK;
        }
        /* ⛔ T64: THIS USED TO CALL cat_send_raw_cmd() AND IT COULD KEY THE
         * RADIO. {"cmd":"TX;"} transmitted on whatever frequency the dial
         * happened to be on, with no band guard and no authentication, in
         * every release up to v1.20.3 - and check_tx_guard.py passed the build
         * because it greps our source for the literal "TX;", which a command
         * arriving over HTTP never is. Discovery is still the point of this
         * action; keying never was. cat_send_external_cmd() is the guarded
         * door, and the checker now refuses a direct raw send from this file. */
        /* T206: the fd, not an address and never a header. cat_send_external_cmd()
         * resolves the peer itself - a caller that could hand it an address
         * could hand it a local one. */
        char why[220];
        esp_err_t e = cat_send_external_cmd(c, httpd_req_to_sockfd(req), why, sizeof(why));
        cJSON_Delete(root);
        if (e == ESP_ERR_NOT_ALLOWED) {
            cJSON *rj = cJSON_CreateObject();
            cJSON_AddBoolToObject(rj, "ok", false);
            cJSON_AddStringToObject(rj, "error", why[0] ? why :
                                    "refused by the band guard or the TX interlock");
            char *rs = cJSON_PrintUnformatted(rj);
            cJSON_Delete(rj);
            httpd_resp_set_status(req, "403 Forbidden");
            httpd_resp_set_type(req, "application/json");
            httpd_resp_sendstr(req, rs ? rs : "{\"ok\":false}");
            if (rs) free(rs);
            return ESP_OK;
        }
        char out[64];
        snprintf(out, sizeof(out), "{\"ok\":%s}", e == ESP_OK ? "true" : "false");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, out);
        return ESP_OK;
    } else if (action && strcmp(action, "qmx_term_probe") == 0) {
        // Open port 2, press Enter, hex-dump the reply to the log. CAT on port 1
        // is not involved, so this cannot take the panadapter down.
        int n = cat_probe_terminal();
        cJSON_Delete(root);
        char out[64];
        snprintf(out, sizeof(out), "{\"ok\":%s,\"bytes\":%d}", n >= 0 ? "true" : "false", n);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, out);
        return ESP_OK;
    } else if (action && strcmp(action, "qmx_ports") == 0) {
        // Read-only: how many virtual COM ports does this radio expose? Decides
        // whether a Tab5 terminal can have its own port or would have to borrow
        // the CAT pipe. Writes nothing to the radio.
        int n = cat_probe_extra_cdc_ports();
        cJSON_Delete(root);
        char out[64];
        snprintf(out, sizeof(out), "{\"ok\":true,\"cdc_ports\":%d}", n);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, out);
        return ESP_OK;
    } else if (action && strcmp(action, "power_off") == 0) {
        // Shut the Tab5 down after putting the radio back into receive. Needs
        // {"confirm":"POWEROFF"} - this is not something to trigger by fat
        // fingers or a stale browser tab, and it does not come back on its own.
        //
        // Deliberately reachable from the API: Randy N4OPI runs a HEADLESS
        // QMX+, and a headless station is exactly where "shut down safely
        // without walking over to it" earns its place.
        const char *c = cJSON_GetStringValue(cJSON_GetObjectItem(root, "confirm"));
        if (!c || strcmp(c, "POWEROFF") != 0) {
            cJSON_Delete(root);
            httpd_resp_set_status(req, "400 Bad Request");
            httpd_resp_sendstr(req, "{\"error\":\"needs confirm=POWEROFF\"}");
            return ESP_OK;
        }
        ESP_LOGW(TAG, "power off requested over HTTP");
        // Answer BEFORE powering down, or the caller sees a dropped connection
        // and cannot tell "it worked" from "it crashed".
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true,\"powering_off\":true}");
        cJSON_Delete(root);
        vTaskDelay(pdMS_TO_TICKS(150));
        ui_power_off_safely();
        return ESP_OK;
    } else if (action && strcmp(action, "wspr_dump") == 0) {
        /* Dev action: write the next N captured windows to the SD card as WAV,
         * so the same audio can be run through real wsprd on a PC. That is the
         * ONLY way to tell a short sensitivity floor from a trace that was
         * never WSPR - the waterfall saturates anything 16 dB over the median
         * and draws QRM and a strong signal identically.
         * {"action":"wspr_dump","cycles":3}
         * Replies with what was actually armed, because 0 means "no card" and
         * that must not look like success. */
        cJSON *jc = cJSON_GetObjectItem(root, "cycles");
        int want = cJSON_IsNumber(jc) ? jc->valueint : 1;
        int armed = wspr_rx_request_dump(want);
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        /* The armed count is IN THE BODY and 0 is reported as ok:false. This
         * endpoint answers "unknown action" with HTTP 200 (see CLAUDE.md), so
         * a status code proves nothing - and "no SD card" must not read as a
         * successful arm, or an hour later the card is simply empty. */
        char body[96];
        snprintf(body, sizeof(body),
                 armed > 0 ? "{\"ok\":true,\"dump_armed\":%d}"
                           : "{\"ok\":false,\"dump_armed\":%d,"
                             "\"error\":\"no SD card mounted\"}", armed);
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "spotmap") == 0) {
        /* Dev action: open/close the Tab5's spot map with nobody at the screen,
         * so its cost to the audio stream can be MEASURED on a WSPR cycle
         * (2026-09-11: a cycle with the map up lost 1.7 % of its audio and
         * decoded nothing). {"action":"spotmap","show":true|false} */
        cJSON *js = cJSON_GetObjectItem(root, "show");
        bool show = cJSON_IsBool(js) ? cJSON_IsTrue(js) : true;
        cJSON_Delete(root);
        bool ok = false;
        if (display_lock(500)) {
            if (show) spot_map_view_show(); else spot_map_view_hide();
            ok = true;
            display_unlock();
        }
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, ok ? (show ? "{\"ok\":true,\"spotmap\":\"shown\"}"
                                           : "{\"ok\":true,\"spotmap\":\"hidden\"}")
                                   : "{\"ok\":false,\"error\":\"display busy\"}");
        return ESP_OK;
    } else if (action && strcmp(action, "selfspot_test") == 0) {
        /* Dev action: inject a fixed synthetic self-spot set (all three
         * sources, every continent, mixed ages) so SelfSpotter's MAP/LIST can
         * be exercised without waiting for real RBN/PSK-self/wsprnet traffic.
         * {"action":"selfspot_test","on":true|false} */
        cJSON *js = cJSON_GetObjectItem(root, "on");
        bool on = cJSON_IsBool(js) ? cJSON_IsTrue(js) : true;
        cJSON_Delete(root);
        bool ok = false;
        if (display_lock(500)) {
            spot_map_view_set_test_spots(on);
            ok = true;
            display_unlock();
        }
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, ok ? (on ? "{\"ok\":true,\"selfspot_test\":\"on\"}"
                                         : "{\"ok\":true,\"selfspot_test\":\"off\"}")
                                   : "{\"ok\":false,\"error\":\"display busy\"}");
        return ESP_OK;
    } else if (action && strcmp(action, "gapfill") == 0) {
        /* Dev action for the capture time-base repair (dsp.c time_base_check):
         * {"action":"gapfill","on":false}            - A/B the repair
         * {"action":"gapfill","drop_ms":200,"every_s":10} - simulate USB loss
         * {"action":"gapfill","every_s":0}           - stop simulating
         * Fields not mentioned are left alone. Replies with the live state, in
         * the BODY - this endpoint answers an unknown action with HTTP 200. */
        cJSON *jon = cJSON_GetObjectItem(root, "on");
        cJSON *jdm = cJSON_GetObjectItem(root, "drop_ms");
        cJSON *jev = cJSON_GetObjectItem(root, "every_s");
        if (cJSON_IsBool(jon)) dsp_gapfill_set_enabled(cJSON_IsTrue(jon));
        if (cJSON_IsNumber(jev))
            dsp_sim_audio_drop(cJSON_IsNumber(jdm) ? (uint32_t)jdm->valueint : 0,
                               (uint32_t)jev->valueint);
        cJSON_Delete(root);
        char body[128];
        snprintf(body, sizeof(body),
                 "{\"ok\":true,\"gapfill\":%s,\"filled_ms\":%u,\"events\":%u}",
                 dsp_gapfill_enabled() ? "true" : "false",
                 (unsigned)(dsp_gapfill_total_samples() / 12),
                 (unsigned)dsp_gapfill_events());
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "spectest") == 0) {
        /* Dev action: replace the spectrum CONTENT with a peak gliding at a
         * known constant rate, leaving every stage after it untouched. It
         * separates "the data is uneven" from "the picture is uneven" - see
         * the long comment at render_set_synthetic() in render.h for why no
         * further counter on the transport could do that.
         * {"action":"spectest","mode":1} on, {"mode":0} off. */
        cJSON *jm = cJSON_GetObjectItem(root, "mode");
        if (cJSON_IsNumber(jm)) render_set_synthetic(jm->valueint);
        cJSON_Delete(root);
        char body[64];
        snprintf(body, sizeof(body), "{\"ok\":true,\"spectest\":%d}",
                 render_get_synthetic());
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "framesync") == 0) {
        /* Isolate the one lever: push a spectrum per display frame (on) or on
         * the old 100 ms timer (off). Frame sync is what the operator chose
         * to keep, so OFF is only a diagnostic - it exists to attribute a
         * future regression to this lever rather than to the three around it.
         * {"action":"framesync","on":false} */
        cJSON *jfs = cJSON_GetObjectItem(root, "on");
        if (cJSON_IsBool(jfs)) render_set_frame_sync(cJSON_IsTrue(jfs));
        cJSON_Delete(root);
        char body[64];
        snprintf(body, sizeof(body), "{\"ok\":true,\"framesync\":%s}",
                 render_get_frame_sync() ? "true" : "false");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "wfbatch") == 0) {
        /* Dev action: how many waterfall rows accumulate before the VIEW
         * moves. Moving it costs the whole 474 kpx carpet whether it moves
         * 1 px or N, so this caps the carpet redraw rate without dropping a
         * single row of history. n=1 is the old behaviour exactly, n=0 is
         * auto (sized from rows/s). A/B needs no reflash.
         * {"action":"wfbatch","n":1} */
        cJSON *jn = cJSON_GetObjectItem(root, "n");
        if (cJSON_IsNumber(jn)) ui_wf_set_shift_batch(jn->valueint);
        cJSON_Delete(root);
        char body[64];
        snprintf(body, sizeof(body), "{\"ok\":true,\"wfbatch\":%d}",
                 ui_wf_get_shift_batch());
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "wspr_guards") == 0) {
        /* Dev action: choose which false-decode guard ACTS. Both are measured
         * regardless, so this exists to compare them on real signals without
         * a reflash. {"action":"wspr_guards","near":1,"slow":0,
         *             "near_hz":10,"slow_cycles":250} */
        cJSON *jn = cJSON_GetObjectItem(root, "near");
        cJSON *js = cJSON_GetObjectItem(root, "slow");
        cJSON *jnh = cJSON_GetObjectItem(root, "near_hz");
        cJSON *jsc = cJSON_GetObjectItem(root, "slow_cycles");
        /* ⛔ ONLY IF A GUARD FIELD IS ACTUALLY PRESENT. Every argument here
         * DEFAULTS rather than persists - absent "near" means 1, i.e.
         * ENFORCED - so a call that meant to set nothing but the deep-search
         * ration below silently turned the NEAR guard on and changed what the
         * very experiment it was setting up would measure. Caught live on
         * 2026-09-10, one cycle after it happened, from this action's own
         * "guards now:" line. A field that is not mentioned must not move. */
        if (jn || js || jnh || jsc) {
            wspr_rx_set_guards(jn ? cJSON_IsTrue(jn) || jn->valueint : 1,
                               jnh ? jnh->valuedouble : 0.0,
                               js ? (cJSON_IsTrue(js) || js->valueint) : 0,
                               jsc ? (unsigned)jsc->valueint : 0u);
        }
        /* "deep": N sets #367's per-cycle deep-search ration live, so the
         * expensive and cheap decoders can be compared on the same band in the
         * same hour instead of across a reflash - which on this bench also
         * costs a QMX power cycle. Absent means leave it alone. */
        cJSON *jd = cJSON_GetObjectItem(root, "deep");
        if (cJSON_IsNumber(jd)) {
            wspr_decode_set_deep_max(jd->valueint);
            ESP_LOGW(TAG, "WSPR deep-search ration set to %d per cycle",
                     wspr_decode_get_deep_max());
        }
    } else if (action && strcmp(action, "freq_fmt_test") == 0) {
        int bad = format_freq_selftest();
        char body[64];
        snprintf(body, sizeof(body), "{\"ok\":%s,\"failures\":%d}", bad ? "false" : "true", bad);
        httpd_resp_sendstr(req, body);
        cJSON_Delete(root);   /* every early return owns root - 2026-11-11 sweep */
        return ESP_OK;
    } else if (action && strcmp(action, "adif_check_test") == 0) {
        /* Runs the checker's own cases on the device. Here because the bench
           machine has no host C compiler, so test/adif_check_harness.c could
           not be run when the checker was written. */
        int bad = adif_check_selftest();
        char body[64];
        snprintf(body, sizeof(body), "{\"ok\":%s,\"failures\":%d}",
                 bad ? "false" : "true", bad);
        httpd_resp_sendstr(req, body);
        cJSON_Delete(root);   /* every early return owns root - 2026-11-11 sweep */
        return ESP_OK;
    } else if (action && strcmp(action, "wspr_clear") == 0) {
        /* Clear the WSPR decode list (Samuel W7STF asked for the button; this
         * is what the browser's copy of it calls).
         *
         * ⛔ THE RING IS ALSO THE UPLOAD QUEUE. Anything not yet published to
         * wsprnet goes with it, not just what is on screen. Both screens
         * confirm before calling it. */
        wspr_spots_clear();
        ESP_LOGI(TAG, "WSPR decode list cleared from the web");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true}");
        cJSON_Delete(root);
        return ESP_OK;
    } else if (action && strcmp(action, "cw_profile") == 0) {
        /* Apply a stored CW profile to the radio (#359).
         *
         * The Tab5 drawer picker and this endpoint both come here, so the two
         * screens cannot disagree about what applying a profile means.
         *
         * NOT a cheap action: eight filter rows, the centre, then MU; to make
         * the radio act on any of it, then the IQ handshake because MU; drops
         * IQ mode. It is queued for the poll task and takes about a second, so
         * a 200 here means "asked for", never "done" - the log line
         * "CW profile applied" is the one that means done. */
        cJSON *ix = cJSON_GetObjectItem(root, "idx");
        int idx = cJSON_IsNumber(ix) ? (int)ix->valuedouble : -1;
        char nm[12] = "";
        uint16_t centre = 0;
        uint8_t  mask = 0;
        if (!settings_get_cw_profile(idx, nm, sizeof(nm), &centre, &mask)) {
            cJSON_Delete(root);
            httpd_resp_set_type(req, "application/json");
            httpd_resp_set_status(req, "400 Bad Request");
            httpd_resp_sendstr(req,
                "{\"ok\":false,\"error\":\"no such profile, or that slot is empty\"}");
            return ESP_OK;
        }
        if (!cat_apply_cw_profile(centre, mask)) {
            cJSON_Delete(root);
            httpd_resp_set_type(req, "application/json");
            httpd_resp_set_status(req, "409 Conflict");
            httpd_resp_sendstr(req,
                "{\"ok\":false,\"error\":\"the radio is not connected\"}");
            return ESP_OK;
        }
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req,
            "{\"ok\":true,\"note\":\"queued - the radio reloads its config, about a second\"}");
        return ESP_OK;
    } else if (action && strcmp(action, "sockets") == 0) {
        /* #313. Names every holder of the 16-entry LWIP socket table. Costs no
           socket of its own, so it is safe to fire while the table is full -
           which is the only moment it is really wanted. Dev action, log only. */
        sock_owners_report("on demand");
        httpd_resp_sendstr(req, "{\"ok\":true,\"note\":\"see the log\"}");
        cJSON_Delete(root);   /* every early return owns root - 2026-11-11 sweep */
        return ESP_OK;
    } else if (action && strcmp(action, "heap") == 0) {
        /* Internal-heap reading for tools/heap_check.py. {"action":"heap","mark":true}
         * restarts the low-water mark, so "min" then belongs to what ran after
         * it and not to the whole boot. ⚠ The periodic HEAP log's min= follows
         * the same mark. No largest-free-block here: that walks the heap with
         * interrupts off. */
        if (cJSON_IsTrue(cJSON_GetObjectItem(root, "mark"))) {
            heap_caps_monitor_local_minimum_free_size_stop();   /* FAIL if not running: fine */
            heap_caps_monitor_local_minimum_free_size_start();
        }
        char body[128];
        snprintf(body, sizeof body, "{\"ok\":true,\"free\":%u,\"min\":%u,\"dma\":%u}",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA));
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        cJSON_Delete(root);
        return ESP_OK;
    } else if (action && strcmp(action, "stacks") == 0) {
        /* One-shot per-task stack headroom. Dev action, serial/diag log only -
           see task_stacks.h for why it must never go on a periodic path. */
        task_stacks_report();
        httpd_resp_sendstr(req, "{\"ok\":true,\"note\":\"see the log\"}");
        cJSON_Delete(root);   /* every early return owns root - 2026-11-11 sweep */
        return ESP_OK;
    } else if (action && strcmp(action, "resmon") == 0) {
        // Hidden developer-only toggle for the resource-monitor overlay. No web
        // UI element references this — it's meant to be fired from the browser
        // console/bookmarklet on the dev's PC.
        ui_resource_monitor_toggle();
    } else if (action && strcmp(action, "wspr_enable") == 0) {
        /* The master switch. Deliberately an /api/cmd action and NOT a drawer
         * control: WSPR ships on the main track before it is finished so that
         * the release carries it and the OTA path can be exercised, and a
         * half-built mode should be reachable by someone who went looking for
         * it rather than offered in a list of settings.
         *
         * {"action":"wspr_enable","on":true}   - and it persists in NVS.
         *
         * Turning it OFF while the page is up also leaves it: otherwise the
         * operator is left standing on a screen the swipe cycle can no longer
         * reach, which is a trap rather than a setting. */
        cJSON *on = cJSON_GetObjectItem(root, "on");
        bool want = on ? (cJSON_IsTrue(on) || on->valueint) : true;
        /* ⛔ SAY SO. This route wrote NVS and logged nothing, and on
         * 2026-10-20 that cost an evening: WSPR had vanished from the swipe
         * cycle, and the only trace of why was a dirty bit inside one of
         * 83,870 `settings: flushed` lines in a 685 MB capture. Finding it
         * meant knowing that DIRTY_WSPR_EN is bit 105 and decoding the
         * bitmap by hand.
         *
         * It matters beyond this bench. The switch is reachable only over the
         * API, so when a user reports "I cannot get to the WSPR page" their
         * diagnostic log is the evidence - and it said nothing either. The
         * hidden tap-unlock in ota_modal.c has always logged; this, the route
         * people actually use, did not.
         *
         * WARN, not INFO: it removes a whole page from the swipe cycle. */
        ESP_LOGW(TAG, "WSPR master switch -> %s (over /api/cmd)",
                 want ? "ENABLED" : "DISABLED - the page leaves the swipe cycle");
        settings_set_wspr_en(want);
        if (!want && ui_mode_get() == UI_MODE_WSPR) {
            wspr_rx_stop();
            ui_request_base_mode_m(UI_MODE_PANADAPTER);
        }
        char buf[96];
        snprintf(buf, sizeof(buf), "{\"ok\":true,\"wspr_en\":%s}",
                 want ? "true" : "false");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, buf);
        cJSON_Delete(root);
        return ESP_OK;
    } else if (action && !strcmp(action, "voice")) {
        /* F17b: {"action":"voice"} reports; "send":1..4 KEYS THE RADIO;
         * "stop":true stops and is never interlocked. */
        const cJSON *jsend = cJSON_GetObjectItem(root, "send");
        char verr[96] = "";
        bool vok = true;
        if (cJSON_IsNumber(jsend)) {
            if (!tx_subnet_cmd_ok(req, root, "voice message TX")) return ESP_OK;
            vok = voice_tx_send(jsend->valueint - 1, verr, sizeof verr) == ESP_OK;
        }
        if (cJSON_IsTrue(cJSON_GetObjectItem(root, "stop"))) voice_tx_stop();
        cJSON_Delete(root);
        cJSON *rj = cJSON_CreateObject();
        cJSON_AddBoolToObject(rj, "ok", vok);
        if (!vok) cJSON_AddStringToObject(rj, "error", verr[0] ? verr : "not sent");
        else if (voice_tx_error()[0]) cJSON_AddStringToObject(rj, "error", voice_tx_error());
        cJSON_AddNumberToObject(rj, "sending", voice_tx_sending() + 1);
        cJSON *slots = cJSON_AddArrayToObject(rj, "slots");
        for (int i = 0; i < VOICE_SLOTS; i++) {
            cJSON *sj = cJSON_CreateObject();
            cJSON_AddStringToObject(sj, "name", voice_tx_name(i));
            cJSON_AddNumberToObject(sj, "seconds", voice_tx_seconds(i));
            cJSON_AddItemToArray(slots, sj);
        }
        char *js = cJSON_PrintUnformatted(rj);
        cJSON_Delete(rj);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, js ? js : "{\"ok\":false}");
        cJSON_free(js);
        return ESP_OK;
    } else if (action && (!strcmp(action, "sstv") || !strcmp(action, "wefax") ||
                          !strcmp(action, "navtex"))) {
        /* F09-F11: {"action":"sstv"|"wefax"|"navtex",...} - net/web_pic.c.
         * {"action":"sstv","on":true} puts the mode in the Tab5's drawer.
         * ⛔ {"action":"sstv","send":"card","send_mode":1} KEYS THE RADIO. */
        const char *send = cJSON_GetStringValue(cJSON_GetObjectItem(root, "send"));
        if (!strcmp(action, "sstv") && send) {
            if (!tx_subnet_cmd_ok(req, root, "SSTV TX")) return ESP_OK;
            const cJSON *jm = cJSON_GetObjectItem(root, "send_mode");
            char serr[96] = "";
            esp_err_t se = sstv_tx_send(send, cJSON_IsNumber(jm) ? jm->valueint : -1, serr, sizeof serr);
            cJSON_Delete(root);
            cJSON *rj = cJSON_CreateObject();
            cJSON_AddBoolToObject(rj, "ok", se == ESP_OK);
            if (se != ESP_OK) cJSON_AddStringToObject(rj, "error", serr[0] ? serr : "not sent");
            char *js = cJSON_PrintUnformatted(rj);
            cJSON_Delete(rj);
            httpd_resp_set_type(req, "application/json");
            httpd_resp_sendstr(req, js ? js : "{\"ok\":false}");
            cJSON_free(js);
            return ESP_OK;
        }
        /* The stop is never interlocked. */
        if (cJSON_IsTrue(cJSON_GetObjectItem(root, "stop"))) sstv_tx_stop();
        const esp_err_t pe = web_pic_cmd(req, action, root);
        cJSON_Delete(root);
        return pe;
    } else if (action && strcmp(action, "olivia") == 0) {
        /* F08: {"action":"olivia","on":true} puts the MODE: OLIVIA button in
         * the drawer (saved in NVS); without "on" it only reports. */
        cJSON *j = cJSON_GetObjectItem(root, "on");
        if (cJSON_IsBool(j)) {
            olivia_mode_set_enabled(cJSON_IsTrue(j));
            ESP_LOGI(TAG, "olivia: %s", cJSON_IsTrue(j) ? "on" : "off");
        }
        cJSON_Delete(root);
        char body[64];
        snprintf(body, sizeof(body), "{\"ok\":true,\"on\":%s}", olivia_mode_enabled() ? "true" : "false");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "wavelog_live") == 0) {
        /* F43: {"action":"wavelog_live","on":true} sends the dial frequency and
         * mode to Cloudlog / Wavelog (api/radio). Without "on" it only reports.
         * One way: nothing is tuned from Wavelog. */
        cJSON *j = cJSON_GetObjectItem(root, "on");
        if (cJSON_IsBool(j)) wavelog_radio_set_enabled(cJSON_IsTrue(j));
        cJSON_Delete(root);
        wavelog_radio_status_t st;
        wavelog_radio_status(&st);
        char body[200];
        snprintf(body, sizeof body,
                 "{\"ok\":true,\"on\":%s,\"sent\":%d,\"status\":%d,\"hz\":%u,\"mode\":\"%s\",\"error\":\"%s\"}",
                 wavelog_radio_enabled() ? "true" : "false", st.sent, st.last_status, st.hz, st.mode, st.error);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
    } else if (action && strcmp(action, "psk31") == 0) {
        /* F06: {"action":"psk31","on":true} puts the MODE: PSK31 button in the
         * drawer (saved in NVS); without "on" it only reports. Receive only. */
        cJSON *j = cJSON_GetObjectItem(root, "on");
        if (cJSON_IsBool(j)) {
            psk31_mode_set_enabled(cJSON_IsTrue(j));
            ESP_LOGI(TAG, "psk31: %s", cJSON_IsTrue(j) ? "on" : "off");
        }
        cJSON_Delete(root);
        char body[64];
        snprintf(body, sizeof(body), "{\"ok\":true,\"on\":%s}", psk31_mode_enabled() ? "true" : "false");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, body);
        return ESP_OK;
#ifdef QMX_CW_DEEP
    } else if (action && strcmp(action, "cw_deep_selftest") == 0) {
        /* F05: load the embedded DeepCW model, run it on 4 s of silence, report
         * the run time and the internal heap cost. Never keys the radio, touches no
         * settings. {"action":"cw_deep_selftest"} */
        const size_t int0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        const size_t ps0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        bool ok = cw_deep_start();
        int ms = -1;
        size_t int1 = int0, ps1 = ps0;
        if (ok) {
            static float zeros[3200];
            for (int i = 0; i < 4; i++) cw_deep_feed(zeros, 3200);
            ms = cw_deep_last_run_ms();
            int1 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
            ps1 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
            cw_deep_stop();
        }
        ESP_LOGI(TAG, "cw_deep selftest: ok %d, run %d ms, internal -%u B, psram -%u B",
                 ok, ms, (unsigned)(int0 - int1), (unsigned)(ps0 - ps1));
        char buf[160];
        snprintf(buf, sizeof(buf), "{\"ok\":%s,\"run_ms\":%d,\"internal_used\":%u,\"psram_used\":%u}",
                 ok ? "true" : "false", ms, (unsigned)(int0 - int1), (unsigned)(ps0 - ps1));
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, buf);
        cJSON_Delete(root);
        return ESP_OK;
#endif
    } else if (action && strcmp(action, "cw_enable") == 0) {
        /* The CW page's master switch. Same shape as wspr_enable above and
         * logged for the same measured reason - a route that writes NVS and
         * says nothing leaves a user's "I cannot get to the CW page" report
         * with no evidence in it.
         *
         * {"action":"cw_enable","on":true}   - and it persists in NVS.
         *
         * ⚠ The page is UNFINISHED, and that is why this switch exists rather
         * than being vestigial like wspr_en: CAT KY has no abort, so a sent
         * message runs to the end of the radio's 80-character buffer. Default
         * OFF ships the firmware without offering that to anyone who did not
         * go looking for it.
         *
         * Turning it OFF while the page is up also leaves it, or the operator
         * is standing on a page whose door has just been removed. */
        cJSON *on = cJSON_GetObjectItem(root, "on");
        bool want = on ? (cJSON_IsTrue(on) || on->valueint) : true;
        ESP_LOGW(TAG, "CW page master switch -> %s (over /api/cmd)",
                 want ? "ENABLED" : "DISABLED - the page loses its drawer door");
        settings_set_cw_page_en(want);
        if (!want && ui_mode_get() == UI_MODE_CW) {
            ui_request_base_mode_m(UI_MODE_PANADAPTER);
        }
        char buf[96];
        snprintf(buf, sizeof(buf), "{\"ok\":true,\"cw_en\":%s}",
                 want ? "true" : "false");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, buf);
        cJSON_Delete(root);
        return ESP_OK;

    } else if (action && strcmp(action, "wspr_net") == 0) {
        /* ⛔ TURNS ON PUBLISHING TO A PUBLIC DATABASE UNDER THE OPERATOR'S
         * CALLSIGN. Off by default and only ever switched here or in an
         * imported config - never as a side effect of anything else.
         *   {"action":"wspr_net","on":true}
         *   {"action":"wspr_net","dry":true}   compose one and LOG it, send nothing
         */
        cJSON *dry = cJSON_GetObjectItem(root, "dry");
        if (dry && (cJSON_IsTrue(dry) || dry->valueint)) {
            const bool got = wsprnet_dry_run();
            httpd_resp_set_type(req, "application/json");
            httpd_resp_sendstr(req, got
                ? "{\"ok\":true,\"note\":\"composed and logged - nothing sent\"}"
                : "{\"ok\":false,\"error\":\"nothing publishable yet\"}");
            cJSON_Delete(root);
            return ESP_OK;
        }
        cJSON *on = cJSON_GetObjectItem(root, "on");
        const bool want = on ? (cJSON_IsTrue(on) || on->valueint) : true;
        settings_set_wspr_net_en(want);
        char buf[128];
        snprintf(buf, sizeof(buf), "{\"ok\":true,\"wspr_net_en\":%s,\"status\":\"%s\"}",
                 want ? "true" : "false", wsprnet_status());
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, buf);
        cJSON_Delete(root);
        return ESP_OK;

    } else if (action && strcmp(action, "wspr_rx") == 0) {
        // Start/stop the WSPR receive slot loop. Entering it sets UI_MODE_WSPR,
        // which diverts the DSP's IQ chain into the capture pre-ring - so the
        // panadapter's spectrum and waterfall freeze while it runs. There is no
        // Tab5 WSPR screen yet; this is the way in.
        cJSON *on = cJSON_GetObjectItem(root, "on");
        bool want = !cJSON_IsBool(on) || cJSON_IsTrue(on);
        if (want) wspr_rx_start(); else wspr_rx_stop();
        char out[128];
        snprintf(out, sizeof(out), "{\"ok\":true,\"running\":%s,\"status\":\"%s\"}",
                 wspr_rx_running() ? "true" : "false", wspr_rx_status());
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, out);
        return ESP_OK;
    } else if (action && strcmp(action, "wspr_selftest") == 0) {
        // Developer probe: synthesize a known WSPR transmission, decode it with
        // the real decoder, and report per-stage milliseconds. Needs no radio,
        // no antenna and no CAT link. This is the feasibility gate in front of
        // the Phase 3 RX slot loop - see wspr_selftest.h. Results are logged,
        // not returned, because the run takes far longer than an HTTP response
        // should wait for.
        bool already = wspr_selftest_running();
        if (!already) wspr_selftest_start();
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, already ? "{\"ok\":false,\"error\":\"already running\"}"
                                        : "{\"ok\":true,\"note\":\"running - see the log, tag wspr_st\"}");
        cJSON_Delete(root);
        return ESP_OK;
    } else if (action && strcmp(action, "wspr_tx_test") == 0) {
        // Developer escape hatch, mirroring panic_test's "prove the mechanism
        // actually runs" reasoning: WSPR TX (main/wspr_tx.c) has no UI trigger
        // yet (Phase 3 in docs/wspr-scope.md), and WSPR_TX_SEND_LIVE defaults
        // to 0 (dry run - see wspr_tx.c's own header), so this is currently
        // the ONLY way to exercise the ~110 s CAT-burst timing/sequencing
        // against real hardware scheduling instead of just trusting the code
        // reading correct. Even with this trigger reachable, nothing is
        // actually transmitted unless WSPR_TX_SEND_LIVE is deliberately
        // flipped to 1 in a rebuild - this endpoint cannot key the radio on
        // its own. No web UI element references it.
        //
        // Optional JSON body fields override the defaults (from settings'
        // my_callsign/my_grid, and a fixed placeholder power/freq): "call",
        // "grid", "power_dbm", "freq_hz".
        SETTINGS_ON_HEAP(wt_s);
        settings_load_all(wt_s);
        // ⛔ THE CALLSIGN, GRID AND DECLARED POWER COME FROM SETTINGS ONLY.
        //
        // This endpoint used to accept "call" and "grid" in the body, falling
        // back to the operator's own. That was a harmless bench affordance while
        // WSPR shipped dark - and it stops being harmless the moment the feature
        // is launched, because it puts an ARBITRARY CALLSIGN ON THE AIR from any
        // browser on the LAN. The operator's instruction is the right rule and
        // it is the same one FT8 already follows: the local user names the
        // callsign and grid, and if they are not set there is no transmission.
        //
        // The declared power went the same way. It is not a local display
        // value: every WSPR spot publishes it worldwide into a scientific
        // database, so it is a CLAIM about this station and belongs with the
        // station's own settings, not in a request body.
        const char *call = wt_s->my_callsign;
        const char *grid = wt_s->my_grid;
        cJSON *freq_j  = cJSON_GetObjectItem(root, "freq_hz");
        int power_dbm  = wt_s->wspr_tx_dbm;
        int freq_hz    = cJSON_IsNumber(freq_j) ? freq_j->valueint : WSPR_TX_DEFAULT_FREQ_HZ;

        // Empty, not just NULL: wspr_tx_build_request() checks the pointer, and
        // an unset callsign is "" rather than NULL, so it would have sailed past
        // that guard and failed later with an encoding error nobody could read.
        if (!call[0] || !grid[0]) {
            cJSON_Delete(root);
            httpd_resp_set_status(req, "409 Conflict");
            httpd_resp_set_type(req, "application/json");
            return httpd_resp_sendstr(req,
                "{\"ok\":false,\"error\":\"set your callsign and grid first - "
                "WSPR will not transmit without them\"}");
        }

        if (!tx_subnet_cmd_ok(req, root, "WSPR test transmission")) return ESP_OK;
        wspr_tx_request_t wt_req;
        char wt_err[80] = "";
        char out[192];
        if (!wspr_tx_build_request(call, grid, power_dbm, freq_hz, &wt_req, wt_err, sizeof(wt_err))) {
            cJSON_Delete(root);
            httpd_resp_set_status(req, "400 Bad Request");
            snprintf(out, sizeof(out), "{\"ok\":false,\"error\":\"%s\"}", wt_err);
            httpd_resp_set_type(req, "application/json");
            httpd_resp_sendstr(req, out);
            return ESP_OK;
        }
        bool armed = wspr_tx_arm(&wt_req, wt_err, sizeof(wt_err));
        cJSON_Delete(root);
        if (!armed) {
            httpd_resp_set_status(req, "409 Conflict");
            snprintf(out, sizeof(out), "{\"ok\":false,\"error\":\"%s\"}", wt_err);
        } else {
            int secs = wspr_tx_seconds_until_next_slot();
            snprintf(out, sizeof(out),
                     "{\"ok\":true,\"call\":\"%s\",\"grid\":\"%s\",\"power_dbm\":%d,"
                     "\"freq_hz\":%d,\"fires_in_s\":%d,\"live\":%s}",
                     wt_req.callsign, wt_req.grid, wt_req.power_dbm, wt_req.audio_freq_hz, secs,
                     wspr_tx_send_live_build() ? "true" : "false");
        }
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, out);
        return ESP_OK;
    } else if (action && strcmp(action, "reset_settings") == 0) {
        // Clear all app settings + memory channels (erases user_nvs on the next
        // boot), keeping the ADIF QSO log and WiFi. Replaces the esptool
        // full-erase for clearing a stuck stored value. Reboots to apply.
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_send(req, "{\"ok\":true,\"rebooting\":true}", HTTPD_RESP_USE_STRLEN);
        factory_reset_request(true, false);
        return ESP_OK;
    } else if (action && strcmp(action, "reset_network") == 0) {
        // Clear WiFi/system NVS state (erases the default nvs partition on the
        // next boot), keeping all app settings. Clears a stuck WiFi/link state
        // that a normal reflash leaves in place. Reboots to apply.
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_send(req, "{\"ok\":true,\"rebooting\":true}", HTTPD_RESP_USE_STRLEN);
        factory_reset_request(false, true);
        return ESP_OK;
    } else {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "unknown action");
        return ESP_FAIL;
    }

    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, display_busy ? "{\"ok\":false,\"error\":\"display busy\"}"
                                      : "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

// Minimal 16bpp BMP (BITMAPFILEHEADER + BITMAPINFOHEADER + BI_BITFIELDS masks)
// wrapping the raw RGB565 framebuffer snapshot. Top-down (negative height) so
// the LVGL row order can be sent as-is.
/* GET /ss.bmp[?x=&y=&w=&h=]
 *
 * The optional crop is there because the full frame is 1280x720 RGB565 = 1.84
 * MB, and on a weak link that does not arrive: measured at -83 dBm RSSI, every
 * fetch truncated between 365 and 632 KB. Small JSON requests were fine
 * throughout, so this is a payload-size problem, not a connectivity one.
 *
 * ⛔ The crop deliberately does NOT scale. Downscaling was the obvious way to
 * shrink it, and it is the wrong tool HERE: the thing most often being checked
 * in a screenshot is a one-pixel-wide WSPR trace or a hairline in the
 * spectrum, and nearest-neighbour can drop such a feature entirely while box
 * averaging dims it. Either would quietly misreport the very thing the
 * screenshot was taken to judge. A crop returns real pixels or nothing.
 *
 * The body is also sent in bounded chunks rather than one 1.84 MB write. That
 * does not make a stalled link succeed, but it stops a single timeout from
 * discarding an entire transfer that was nearly complete. */
#define SS_CHUNK_BYTES 32768

static esp_err_t ss_bmp_handler(httpd_req_t *req)
{
    uint8_t *buf = NULL;          /* NULL => streaming from the panel frame buffer */
    size_t size;
    uint32_t w, h;

    /* ⭐ FRAME BUFFER FIRST, and the allocating snapshot only as a fallback.
     *
     * lv_snapshot_take_to_buf() re-renders the tree into 1.8 MB of CONTIGUOUS
     * PSRAM. On the WSPR page that is not available - 2026-09-12, operator
     * trying to photograph the spot map: 2.26 MB free, 1.31 MB largest block,
     * short by 467 KB. Fragmented, not exhausted, and waiting does not help
     * (PSRAM moves only ~350 KB across a WSPR cycle, so those capture windows
     * are held rather than freed).
     *
     * The panel's own frame buffer needs no allocation at all, and it is the
     * better source anyway: it is literally what is on the glass, so it
     * already includes the top layer that the snapshot path had to composite
     * by hand, and it needs none of that path's defensive scroll-zeroing or
     * lv_anim_delete_all() - which used to stop every breathing animation on
     * screen just to take a picture. */
    const bool streaming = (screenshot_fb_begin(&w, &h) == ESP_OK);
    if (streaming) {
        size = (size_t)w * h * 2;
    } else if (screenshot_capture_rgb565(&buf, &size, &w, &h) != ESP_OK) {
        /* ⛔ NOT a bare 500. "Server has encountered an unexpected error" in a
         * browser tab is the least useful sentence this firmware can produce -
         * it names nothing, and the operator reported exactly that. A full
         * frame is 1.8 MB of CONTIGUOUS PSRAM, and on the WSPR page, whose
         * capture windows are megabytes each, that is simply not always
         * available. Say so, and say what to do about it. */
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_set_type(req, "text/plain");
        httpd_resp_sendstr(req,
            "Screenshot unavailable: could not reserve 1.8 MB of contiguous "
            "PSRAM for the frame.\n\n"
            "This is most likely because WSPR is running - its capture windows "
            "are megabytes each. Try again from the panadapter page, or between "
            "WSPR cycles.\n\n"
            "The diagnostic log records the free and largest-block figures at "
            "the moment it failed.\n");
        return ESP_OK;
    }

    /* Crop window, defaulting to the whole frame. Clamped to the image rather
     * than rejected: a caller asking for more than exists wants what exists. */
    uint32_t cx = 0, cy = 0, cw = w, ch = h;
    char q[128];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        char v[16];
        if (httpd_query_key_value(q, "x", v, sizeof(v)) == ESP_OK) cx = (uint32_t)strtoul(v, NULL, 10);
        if (httpd_query_key_value(q, "y", v, sizeof(v)) == ESP_OK) cy = (uint32_t)strtoul(v, NULL, 10);
        if (httpd_query_key_value(q, "w", v, sizeof(v)) == ESP_OK) cw = (uint32_t)strtoul(v, NULL, 10);
        if (httpd_query_key_value(q, "h", v, sizeof(v)) == ESP_OK) ch = (uint32_t)strtoul(v, NULL, 10);
    }
    if (cx >= w) cx = w - 1;
    if (cy >= h) cy = h - 1;
    if (cw == 0 || cw > w - cx) cw = w - cx;
    if (ch == 0 || ch > h - cy) ch = h - cy;

    const bool cropped = (cx || cy || cw != w || ch != h);
    size = (size_t)cw * ch * 2;

    uint8_t header[66] = {0};
    header[0] = 'B';
    header[1] = 'M';

    uint32_t file_size = (uint32_t)(sizeof(header) + size);
    uint32_t off_bits  = sizeof(header);
    uint32_t info_size = 40;
    int32_t  width     = (int32_t)cw;
    int32_t  height    = -(int32_t)ch;  // negative = top-down DIB
    uint16_t planes    = 1;
    uint16_t bpp       = 16;
    uint32_t comp      = 3;  // BI_BITFIELDS
    uint32_t img_size  = (uint32_t)size;
    uint32_t r_mask    = 0xF800;
    uint32_t g_mask    = 0x07E0;
    uint32_t b_mask    = 0x001F;

    memcpy(&header[2],  &file_size, 4);
    memcpy(&header[10], &off_bits,  4);
    memcpy(&header[14], &info_size, 4);
    memcpy(&header[18], &width,     4);
    memcpy(&header[22], &height,    4);
    memcpy(&header[26], &planes,    2);
    memcpy(&header[28], &bpp,       2);
    memcpy(&header[30], &comp,      4);
    memcpy(&header[34], &img_size,  4);
    memcpy(&header[54], &r_mask,    4);
    memcpy(&header[58], &g_mask,    4);
    memcpy(&header[62], &b_mask,    4);

    // Gyula HA3HZ, 2026-09-17: "If I don't include the time and location in
    // the screenshot filename, the image itself doesn't convey much
    // information... have the date and time included in the screenshot
    // filename; this would save me from having to use the keyboard every
    // time." "inline" (not "attachment") is unchanged on purpose - this
    // still opens/previews in the browser tab exactly as before, but the
    // SUGGESTED filename a "Save image as" offers now carries the moment
    // it was taken instead of a fixed "ss.bmp" every single time.
    char cd[64];
    time_t now = time(NULL);
    struct tm tm_utc;
    gmtime_r(&now, &tm_utc);
    snprintf(cd, sizeof(cd), "inline; filename=qmx-shot-%04d%02d%02d-%02d%02d%02d.bmp",
             tm_utc.tm_year + 1900, tm_utc.tm_mon + 1, tm_utc.tm_mday,
             tm_utc.tm_hour, tm_utc.tm_min, tm_utc.tm_sec);

    httpd_resp_set_type(req, "image/bmp");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Content-Disposition", cd);

    esp_err_t err = httpd_resp_send_chunk(req, (const char *)header, sizeof(header));

    if (streaming) {
        /* ⭐ FREEZE FIRST, so what leaves is ONE INSTANT, not several seconds
         * of a live, moving screen.
         *
         * Steffen OZ1LAV, 2026-09-26: this used to read
         * screenshot_fb_row() live, row by row, for the whole ~15 s the
         * transfer takes over a weak link. The panadapter/waterfall kept
         * redrawing into that same buffer the entire time, so the top of the
         * image was an older frame than the bottom - a zig-zag, not damage.
         * screenshot_fb_freeze() copies the crop out under the display lock
         * in one shot (microseconds, not seconds) before any of it is sent.
         *
         * It needs cw*ch*2 bytes of CONTIGUOUS PSRAM to do that - the same
         * kind of allocation screenshot_capture_rgb565() needs for a full
         * frame, just sized to the crop instead of always 1.8 MB. When that
         * is not available (the WSPR page's fragmented PSRAM - see this
         * file's own header comment on this handler), fall back to the OLD
         * live-row behaviour rather than fail outright: a possibly-torn
         * screenshot beats none. */
        uint16_t *frozen = NULL;
        esp_err_t fe = screenshot_fb_freeze(cx, cy, cw, ch, &frozen);

        if (fe == ESP_OK) {
            size_t total = (size_t)cw * ch * 2;
            for (size_t off = 0; off < total && err == ESP_OK; off += SS_CHUNK_BYTES) {
                size_t n = total - off;
                if (n > SS_CHUNK_BYTES) n = SS_CHUNK_BYTES;
                err = httpd_resp_send_chunk(req, (const char *)frozen + off, n);
            }
            heap_caps_free(frozen);
        } else {
            ESP_LOGW(TAG, "ss.bmp: could not freeze a %ux%u copy (%s) - "
                          "streaming the live framebuffer instead; the image "
                          "may tear if the screen updates during the transfer",
                     (unsigned)cw, (unsigned)ch, esp_err_to_name(fe));

            /* ⛔ BATCH THE ROWS. SENDING ONE CHUNK PER ROW KILLED THE WIFI LINK.
             *
             * The first version of this sent each 2,560-byte row as its own
             * httpd chunk - 720 small TCP writes across ~15 s, where the old
             * whole-frame path sent 56 x 32 KB. The operator hit it
             * immediately: "it is super annoying that we need a restart
             * whenever i take a screenshot". The serial log has the
             * mechanism, and it is not a crash - esp_hosted's SDIO write path
             * filled with "slave unresponsive after 8 tries - dropping
             * frame", and at 32 consecutive failures it took the last-resort
             * "link is dead, restarting".
             *
             * So the chunk size was never incidental: it is what keeps this
             * transfer inside what the C6 link will take. Rows are
             * accumulated into one SS_CHUNK_BYTES buffer and sent when the
             * next row will not fit, which restores the old traffic shape
             * while keeping the whole point of this fallback - no 1.8 MB
             * contiguous allocation. */
            const uint32_t row_bytes = cw * 2;
            uint8_t *acc = heap_caps_malloc(SS_CHUNK_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!acc) {
                screenshot_fb_end();
                httpd_resp_send_chunk(req, NULL, 0);
                return ESP_FAIL;
            }
            size_t used = 0;
            for (uint32_t r = 0; r < ch && err == ESP_OK; r++) {
                if (used + row_bytes > SS_CHUNK_BYTES) {
                    err = httpd_resp_send_chunk(req, (const char *)acc, used);
                    used = 0;
                    if (err != ESP_OK) break;
                }
                screenshot_fb_row(cy + r, cx, cw, (uint16_t *)(acc + used));
                used += row_bytes;
            }
            if (err == ESP_OK && used > 0)
                err = httpd_resp_send_chunk(req, (const char *)acc, used);
            heap_caps_free(acc);
        }
        screenshot_fb_end();
    } else if (cropped) {
        /* Row by row: the crop is not contiguous in the source buffer. */
        const uint32_t row_bytes = cw * 2;
        for (uint32_t r = 0; r < ch && err == ESP_OK; r++) {
            const uint8_t *src = buf + (size_t)(cy + r) * w * 2 + (size_t)cx * 2;
            err = httpd_resp_send_chunk(req, (const char *)src, row_bytes);
        }
    } else {
        for (size_t off = 0; off < size && err == ESP_OK; off += SS_CHUNK_BYTES) {
            size_t n = size - off;
            if (n > SS_CHUNK_BYTES) n = SS_CHUNK_BYTES;
            err = httpd_resp_send_chunk(req, (const char *)(buf + off), n);
        }
    }

    if (err == ESP_OK) {
        err = httpd_resp_send_chunk(req, NULL, 0);
    }

    if (buf) heap_caps_free(buf);
    return err;
}

// GET /api/log — download the diagnostic ring buffer as a text file.
// Empty (or capture disabled) returns a short hint instead of a blank file.
static esp_err_t log_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=qmx-log.txt");

    // Pause the spectrum stream so this download has the WiFi TX path to itself.
    webserver_ws_set_paused(true);

    size_t n = diag_log_size();
    esp_err_t err;
    if (n == 0) {
        // Always-on capture, so this is rare (only right after a clear before
        // anything new is logged).
        err = httpd_resp_sendstr(req, "(diagnostic log empty — reload after activity)\n");
    } else {
        /* Streamed in 16 KB pieces straight from the ring. It copied the whole
         * download (up to 5 MB) into one buffer first, which the WSPR page's
         * PSRAM cannot give - see diag_log_dl_begin(). */
        enum { LOG_CHUNK = 16 * 1024 };
        char *buf = heap_caps_malloc(LOG_CHUNK, MALLOC_CAP_SPIRAM);
        if (!buf) {
            ESP_LOGE(TAG, "/api/log: no %d B buffer - download refused", LOG_CHUNK);
            err = httpd_resp_send_500(req);
        } else {
            uint64_t end, pos = diag_log_dl_begin(&end);
            size_t sent = 0;
            err = ESP_OK;
            while (pos < end && err == ESP_OK) {
                uint64_t left = end - pos, next = pos;
                size_t got = diag_log_read_from(pos, buf,
                                 left > LOG_CHUNK ? LOG_CHUNK : (size_t)left, &next);
                if (got == 0) break;
                err = httpd_resp_send_chunk(req, buf, got);
                sent += got;
                pos = next;
            }
            if (err == ESP_OK) err = httpd_resp_send_chunk(req, NULL, 0);
            heap_caps_free(buf);
            // Mark it sent only once it all went, so the next download is
            // fresh since this one. The ring and the SD/flash copies are not
            // touched (see diag_log_clear()).
            if (err == ESP_OK) diag_log_clear();
            else ESP_LOGE(TAG, "/api/log: send failed after %u of %u B (err 0x%x)",
                          (unsigned)sent, (unsigned)n, err);
        }
    }

    webserver_ws_set_paused(false);
    return err;
}

// GET /api/log/saved — download the persisted diagnostic log. Unlike /api/log
// (the live PSRAM ring, wiped on reboot), this survives power-off — the POTA
// "log in the field, download at home" path and the post-crash lead-up.
//
// Stream one file's content as response chunks WITHOUT sending the
// terminating chunk, so several files can be concatenated into one
// download. Returns bytes streamed (0 if the file doesn't exist).
static size_t stream_file_part(httpd_req_t *req, const char *path, esp_err_t *err)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char buf[1024];
    size_t n, total = 0;
    while (*err == ESP_OK && (n = fread(buf, 1, sizeof(buf), f)) > 0) {
        *err = httpd_resp_send_chunk(req, buf, (ssize_t)n);
        total += n;
    }
    /* fread() returns 0 for a read error exactly as it does for EOF, so
     * without this the caller concatenates a SHORT file and still terminates
     * the download cleanly. Measured on the file browser's copy of this loop,
     * 2026-10-04: 1336320 of 1725818 bytes delivered, no error anywhere. */
    if (*err == ESP_OK && ferror(f)) {
        ESP_LOGE(TAG, "stream %s: READ error after %u bytes - failing the "
                      "download rather than concatenating a short file",
                 path, (unsigned)total);
        *err = ESP_FAIL;
    }
    fclose(f);
    return total;
}

static esp_err_t saved_log_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=qmx-log-saved.txt");

    // Always serve the FLASH-persisted copy (rotated older generation first,
    // then the current file) - it is written every 30 s regardless of WiFi
    // or SD state, so it is always the freshest survivor of a crash, which
    // is what this endpoint exists for. The endpoint used to prefer the SD
    // card's qmx-log.txt whenever a card was mounted, which was wrong twice
    // over since the v1.3.2 WiFi-aware SD gate: with WiFi on the card file
    // either doesn't exist (Dennis WN4FLA got the empty placeholder right
    // after a crash, 2026-08-03) or is a STALE snapshot frozen at the last
    // WiFi-off session (operator's own unit served a months-old 512 KB
    // fragment) - both masking the fresh flash copy. The card's full deep
    // history remains available via the /files browser.
    esp_err_t err = ESP_OK;
    size_t total = 0;
    total += stream_file_part(req, diag_log_persist_path_rotated(), &err);
    total += stream_file_part(req, diag_log_persist_path(), &err);
    if (total == 0)
        return httpd_resp_sendstr(req, "(no saved diagnostic log yet)\n");
    /* Same rule as /api/adif: never cap a failed body with a valid terminator.
     * A diagnostic log silently missing its tail is worse than a download that
     * visibly failed - the tail is the part with the fault in it. */
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "/api/log/saved: send failed after %u bytes (err 0x%x) - aborting rather "
                      "than serving a truncated log that looks complete", (unsigned)total, err);
        return ESP_FAIL;
    }
    httpd_resp_send_chunk(req, NULL, 0);
    return err;
}

// GET /api/adif — download the ADIF QSO log from SPIFFS.
//
// ?activation=<REF> filters to the QSOs of ONE activation, which is what POTA
// and SOTA actually want uploaded - a park's log, not your whole life's. The
// filter is a line-wise MY_SIG_INFO match, which works because adif_log.c
// writes exactly one record per line. Case-insensitive, since a reference can
// reach the log from a config import or a hand edit in a different case.
static esp_err_t adif_get_handler(httpd_req_t *req)
{
    char act[24] = "";
    char date[16] = "";
    {
        size_t qlen = httpd_req_get_url_query_len(req) + 1;
        if (qlen > 1 && qlen < 256) {
            char q[256];
            if (httpd_req_get_url_query_str(req, q, qlen) == ESP_OK) {
                httpd_query_key_value(q, "activation", act, sizeof(act));
                httpd_query_key_value(q, "date", date, sizeof(date));
            }
        }
    }

    // ?date=today (or YYYYMMDD) filters to one day's QSOs, and the file is named
    // for that day. Gyula HA3HZ files each day's contacts into cqrlog and needs
    // to tell the downloads apart: "Downloading the ADIF log daily and marking
    // the date in the downloaded file would be good."
    //
    // Resolved from the system clock, which is UTC on this device - the same
    // basis as the QSO_DATE field being matched, so "today" means the same thing
    // to both. A malformed value is treated as no filter rather than silently
    // matching nothing, since an empty ADIF looks like a lost log.
    char day[9] = "";
    if (date[0]) {
        if (strcasecmp(date, "today") == 0) {
            time_t now = time(NULL);
            struct tm tm;
            gmtime_r(&now, &tm);
            strftime(day, sizeof(day), "%Y%m%d", &tm);
        } else if (strlen(date) == 8) {
            bool digits = true;
            for (int i = 0; i < 8; i++) if (!isdigit((unsigned char)date[i])) digits = false;
            if (digits) snprintf(day, sizeof(day), "%s", date);
        }
        if (!day[0]) ESP_LOGW(TAG, "/api/adif: ignoring unusable date '%s'", date);
    }

    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char cd[80];
    if (act[0]) {
        // Name the file after the reference - an activator ends up with one
        // file per park and needs to tell them apart later.
        snprintf(cd, sizeof(cd), "attachment; filename=%s.adi", act);
        httpd_resp_set_hdr(req, "Content-Disposition", cd);
    } else if (day[0]) {
        snprintf(cd, sizeof(cd), "attachment; filename=qso-%.4s-%.2s-%.2s.adi",
                 day, day + 4, day + 6);
        httpd_resp_set_hdr(req, "Content-Disposition", cd);
    } else {
        httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=qso.adi");
    }

    // Pause the spectrum stream so this download has the WiFi TX path to itself.
    webserver_ws_set_paused(true);

    FILE *f = fopen(adif_log_file_path(), "r");
    if (!f) {
        esp_err_t err = httpd_resp_sendstr(req,
            "<ADIF_VER:5>3.1.4 <PROGRAMID:13>QMX-Panadapter <EOH>\n");
        webserver_ws_set_paused(false);
        return err;
    }

    esp_err_t err = ESP_OK;
    if (!act[0] && !day[0]) {
        char buf[1024];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && err == ESP_OK)
            err = httpd_resp_send_chunk(req, buf, (ssize_t)n);
        /* Same as stream_file_part(): a read error is indistinguishable from
         * EOF here, and this one serves the ADIF LOG - a silently short
         * export is a backup that restores fewer QSOs than it should. */
        if (err == ESP_OK && ferror(f)) {
            ESP_LOGE(TAG, "adif export: READ error - failing rather than "
                          "serving a truncated log");
            err = ESP_FAIL;
        }
    } else {
        // Line-wise so each record can be tested. The header line is always
        // emitted - an ADIF file without one is rejected by most loggers even
        // when every record in it is valid.
        char needle[40];
        if (act[0])
            snprintf(needle, sizeof(needle), "<MY_SIG_INFO:%u>%s", (unsigned)strlen(act), act);
        else
            snprintf(needle, sizeof(needle), "<QSO_DATE:8>%s", day);
        char line[1024];
        bool header_done = false;
        while (fgets(line, sizeof(line), f) && err == ESP_OK) {
            bool keep;
            if (!header_done) { header_done = true; keep = true; }
            else {
                keep = false;
                for (const char *p = line; *p && !keep; p++)
                    if (strncasecmp(p, needle, strlen(needle)) == 0) keep = true;
            }
            if (keep) err = httpd_resp_send_chunk(req, line, (ssize_t)strlen(line));
        }
    }
    fclose(f);
    /* The terminating 0-length chunk MUST NOT be sent if the body failed
     * partway. It closes the chunked stream cleanly, so a transfer that died at
     * record 220 of 462 arrives as a WELL-FORMED ADIF FILE THAT IS SIMPLY
     * SHORT: the browser reports success, the log viewer says "220 QSOs", and a
     * download kept as a backup or uploaded to a logbook has silently lost half
     * the contacts. That is what Gyula HA3HZ reported as "the website shows 220
     * lines of LOG data" with 462 in his log.
     *
     * Returning ESP_FAIL without the terminator makes httpd close the socket,
     * so the client sees an aborted download and can retry - the honest
     * outcome. Same rule as the WebSocket partial write in #193: a transfer we
     * are committed to must be finished or visibly broken, never quietly
     * truncated into something that looks whole. */
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "/api/adif: send failed mid-file (err 0x%x) - aborting the connection "
                      "rather than serving a short log that looks complete", err);
        webserver_ws_set_paused(false);
        return ESP_FAIL;
    }
    httpd_resp_send_chunk(req, NULL, 0);
    webserver_ws_set_paused(false);
    return err;
}

// POST /api/adif/clear — erase all logged QSOs.
static esp_err_t adif_clear_handler(httpd_req_t *req)
{
    adif_log_clear();
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

// 1 MB. The old 256 KB cap was arbitrary and reachable: the body is allocated
// from PSRAM, and a log people are told to keep for years runs past 256 KB at
// roughly 1200 QSOs.
#define ADIF_IMPORT_MAX_BYTES (1024 * 1024)

// The counts an import reply carries, in one place because two endpoints send
// them (an uploaded file and the SD card's own mirror) and they must not drift.
//
// "added" alone is not enough to describe an import, and saying so is the whole
// point: 0 added because everything was already logged and 0 added because
// nothing could be read look identical to a caller and mean opposite things.
// The page next door already learned this - the config import carries a comment
// about a user erasing his unit over an "applied: 0" that meant a bad file.
static void adif_import_add_counts(cJSON *root, const adif_import_result_t *ir, int added)
{
    cJSON_AddBoolToObject(root, "ok", added >= 0);
    cJSON_AddNumberToObject(root, "added", added < 0 ? 0 : added);
    cJSON_AddNumberToObject(root, "found", ir->found);
    cJSON_AddNumberToObject(root, "duplicate", ir->duplicate);
    cJSON_AddNumberToObject(root, "unreadable", ir->unreadable);
    cJSON_AddNumberToObject(root, "replaced", ir->replaced);
    cJSON_AddNumberToObject(root, "total", adif_log_count());
}

// Advance the QRZ/eQSL/LoTW cursors past everything now in the log, so a
// restored history is not re-sent to three logbooks as if it were new. Shared
// by both restore endpoints for the same reason the counts are.
static void adif_import_mark_uploaded(void)
{
    uint32_t n = (uint32_t)adif_log_count();
    settings_set_qrz_uploaded_n(n);
    settings_set_eqsl_uploaded_n(n);
    settings_set_lotw_uploaded_n(n);
    settings_set_cloudlog_uploaded_n(n);   // #171 - was missing: Cloudlog would re-send a restore
}

// POST /api/adif/import?mark_uploaded=1 — merge records from an uploaded
// ADIF file (Randy N4OPI: a clean erase-and-reinstall left him with no way
// to get his downloaded log's worked-station history back). Body is the raw
// ADIF file text, same as what the browser's own "ADIF download" produced
// or any other logger's export.
//
// mark_uploaded defaults ON: the overwhelmingly common reason to restore a
// log is that these contacts were already sent to QRZ/eQSL/LoTW before the
// wipe, and advancing the cursors past them is what stops the next upload
// pass from re-sending the whole restored history as if it were new. A
// caller importing contacts that were genuinely never uploaded can pass 0.
static esp_err_t adif_import_handler(httpd_req_t *req)
{
    int total = req->content_len;
    // 1 MB rather than the old 256 KB: the body is PSRAM-allocated (15 MB
    // free) and 256 KB is only about 1200 \"SOs of a log meant to last years.
    if (total <= 0 || total > ADIF_IMPORT_MAX_BYTES) {
        // JSON, not httpd_resp_send_err(): the browser parses this reply as
        // JSON either way, so the HTML error page reached the user as a raw
        // "SyntaxError" instead of a sentence saying the file was too big.
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req,
            "{\"ok\":false,\"error\":\"That file is too big to import (1 MB maximum).\"}");
    }
    char *body = heap_caps_malloc(total + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!body) return httpd_resp_send_500(req);
    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, body + got, total - got);
        // A socket timeout mid-body means a slow link, not a failed upload.
        // This board's WiFi produces exactly that, and treating it as fatal
        // threw away a whole 90 KB restore on one late segment.
        if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (r <= 0) {
            free(body);
            httpd_resp_set_status(req, "400 Bad Request");
            httpd_resp_set_type(req, "application/json");
            return httpd_resp_sendstr(req,
                "{\"ok\":false,\"error\":\"The upload did not finish - try again.\"}");
        }
        got += r;
    }
    body[got] = '\0';

    /* ⛔ QUERY PARSED BEFORE THE IMPORT, and the buffer sized for BOTH
     * parameters. It used to be read afterwards into char q[16], which is one
     * byte short of "mark_uploaded=1&update=1" - the second parameter would
     * have been truncated away and silently ignored. */
    char q[64] = "";
    bool mark_uploaded = true;
    bool update_existing = false;
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        char v[4];
        if (httpd_query_key_value(q, "mark_uploaded", v, sizeof(v)) == ESP_OK)
            mark_uploaded = (v[0] != '0');
        if (httpd_query_key_value(q, "update", v, sizeof(v)) == ESP_OK)
            update_existing = (v[0] != '0');
    }

    adif_import_result_t ir;
    int added = update_existing ? adif_log_import_update(body, &ir)
                                : adif_log_import_ex(body, &ir);
    free(body);
    /* ⛔ NOT IN UPDATE MODE, AND THE TWO GENUINELY CONFLICT. Removing the
     * stale versions already stepped the cursors back past them, so a corrected
     * record now sits beyond the cursor and will be re-sent - which is the
     * point, since the copy at QRZ/eQSL/LoTW is the one carrying the error.
     * Marking everything uploaded here would put the cursor past the
     * corrections and they would never leave the device. The unchanged records
     * keep their existing cursor position either way. */
    if (added > 0 && mark_uploaded && !update_existing) adif_import_mark_uploaded();

    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);
    adif_import_add_counts(root, &ir, added);
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return err;
}

// POST /api/award/import[?eqsl=1] - issue 25 roster, slice 1. The body is a
// LoTW QSL report (lotwreport.adi) or a Wavelog / logger ADIF export. It is
// parsed as it arrives, in pieces, and only the 4.8 KB DXCC table is kept:
// a LoTW report runs to several MB, which is why this is not /api/adif/import
// (1 MB cap, whole body in PSRAM, and it would add the QSOs to the log).
// POST /api/award/import?clear=1 forgets the reference.
#define AWARD_IMPORT_MAX_BYTES (64 * 1024 * 1024)
static esp_err_t award_reply_err(httpd_req_t *req, const char *msg)
{
    httpd_resp_set_status(req, "400 Bad Request");
    httpd_resp_set_type(req, "application/json");
    cJSON *r = cJSON_CreateObject();
    if (!r) return httpd_resp_send_500(req);
    cJSON_AddFalseToObject(r, "ok");
    cJSON_AddStringToObject(r, "error", msg);
    char *out = cJSON_PrintUnformatted(r);
    cJSON_Delete(r);
    if (!out) return httpd_resp_send_500(req);
    esp_err_t e = httpd_resp_sendstr(req, out);
    cJSON_free(out);
    return e;
}

static esp_err_t award_import_handler(httpd_req_t *req)
{
    char q[48] = "", v[4];
    unsigned flags = AWARD_CFM_DEFAULT;
    if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK) {
        if (httpd_query_key_value(q, "clear", v, sizeof v) == ESP_OK && v[0] == '1') {
            award_ref_clear();
            httpd_resp_set_type(req, "application/json");
            return httpd_resp_sendstr(req, "{\"ok\":true,\"cleared\":true}");
        }
        // ?wavelog=1: pull from Wavelog now, in the background. The result is
        // read back from GET /api/award ("wavelog"), as the roster window does.
        if (httpd_query_key_value(q, "wavelog", v, sizeof v) == ESP_OK && v[0] == '1') {
            wavelog_pull_request();
            httpd_resp_set_type(req, "application/json");
            return httpd_resp_sendstr(req, "{\"ok\":true,\"pulling\":true}");
        }
        if (httpd_query_key_value(q, "eqsl", v, sizeof v) == ESP_OK && v[0] == '1')
            flags |= AWARD_CFM_EQSL;
    }
    int total = req->content_len;
    if (total <= 0 || total > AWARD_IMPORT_MAX_BYTES)
        return award_reply_err(req, "Empty or too big (64 MB maximum).");
    award_import_t *im = award_import_begin(flags);
    char *buf = heap_caps_malloc(8192, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!im || !buf) {
        if (im) award_import_abort(im);
        free(buf);
        return httpd_resp_send_500(req);
    }
    int got = 0;
    int64_t t0 = esp_timer_get_time();
    while (got < total) {
        int want = total - got < 8192 ? total - got : 8192;
        int r = httpd_req_recv(req, buf, want);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;   // slow link, as in adif_import_handler
        if (r <= 0) {
            award_import_abort(im);
            free(buf);
            return award_reply_err(req, "The upload did not finish - try again. The reference is unchanged.");
        }
        if (!award_import_feed(im, buf, (size_t)r)) {
            award_import_abort(im);
            free(buf);
            return award_reply_err(req, "This is not an ADIF log (no <EOR> in 32 KB). The reference is unchanged.");
        }
        got += r;
    }
    free(buf);
    award_parse_stats_t st;
    char err[96] = "";
    if (!award_import_end(im, &st, err, sizeof err)) return award_reply_err(req, err);
    int64_t ms = (esp_timer_get_time() - t0) / 1000;

    award_summary_t sm;
    award_summary(AWARD_BAND_ANY, &sm);
    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);
    cJSON_AddTrueToObject(root, "ok");
    cJSON_AddNumberToObject(root, "bytes", got);
    cJSON_AddNumberToObject(root, "ms", (double)ms);
    cJSON_AddNumberToObject(root, "records", st.records);
    cJSON_AddNumberToObject(root, "added", st.added);
    cJSON_AddNumberToObject(root, "no_entity", st.no_entity);
    cJSON_AddNumberToObject(root, "confirmed_qsos", st.confirmed);
    cJSON_AddNumberToObject(root, "dxcc_field", st.dxcc_field);
    cJSON_AddNumberToObject(root, "dxcc_disagree", st.dxcc_disagree);
    cJSON_AddNumberToObject(root, "ref_worked", sm.ref_worked);
    cJSON_AddNumberToObject(root, "ref_confirmed", sm.ref_confirmed_e);
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t e = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return e;
}

// GET /api/award[?band=20m][&call=K1ABC] - entity counts (reference and own log
// merged), how far the own-log table is, and optionally one call's state.
static esp_err_t award_get_handler(httpd_req_t *req)
{
    char q[64] = "", bandv[8] = "", call[20] = "";
    if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK) {
        httpd_query_key_value(q, "band", bandv, sizeof bandv);
        httpd_query_key_value(q, "call", call, sizeof call);
    }
    int band = bandv[0] ? award_band_index(bandv) : AWARD_BAND_ANY;
    if (bandv[0] && band < 0) return award_reply_err(req, "Unknown band.");
    award_tick(50000);   // a status read may spend 50 ms catching up
    award_summary_t sm;
    award_summary(band, &sm);
    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);
    cJSON_AddTrueToObject(root, "ok");
    cJSON_AddStringToObject(root, "band", band == AWARD_BAND_ANY ? "mixed" : award_band_name(band));
    cJSON_AddNumberToObject(root, "worked", sm.worked);
    cJSON_AddNumberToObject(root, "confirmed", sm.confirmed);
    cJSON_AddBoolToObject(root, "own_ready", sm.own_ready);
    cJSON_AddNumberToObject(root, "own_pairs", sm.own_pairs);
    cJSON_AddBoolToObject(root, "ref_loaded", sm.ref_loaded);
    if (sm.ref_loaded) {
        cJSON_AddNumberToObject(root, "ref_records", sm.ref_records);
        cJSON_AddNumberToObject(root, "ref_confirmed_qsos", sm.ref_confirmed);
        cJSON_AddNumberToObject(root, "ref_worked", sm.ref_worked);
        cJSON_AddNumberToObject(root, "ref_confirmed", sm.ref_confirmed_e);
        cJSON_AddBoolToObject(root, "ref_eqsl", (sm.ref_flags & AWARD_CFM_EQSL) != 0);
        cJSON_AddNumberToObject(root, "ref_time", (double)sm.ref_time);
    }
    {
        wavelog_pull_status_t ws;
        wavelog_pull_status(&ws);
        cJSON *w = cJSON_AddObjectToObject(root, "wavelog");
        if (w) {
            cJSON_AddBoolToObject(w, "busy", ws.busy);
            cJSON_AddBoolToObject(w, "ok", ws.ok);
            cJSON_AddNumberToObject(w, "when", (double)ws.when);
            cJSON_AddNumberToObject(w, "rows", ws.rows);
            cJSON_AddNumberToObject(w, "worked", ws.worked);
            cJSON_AddNumberToObject(w, "confirmed", ws.confirmed);
            cJSON_AddStringToObject(w, "msg", ws.msg);
        }
    }
    if (call[0]) {
        static const char *const NAMES[] = {"unknown", "new", "worked", "confirmed"};
        uint16_t dx;
        award_state_t st = award_state_for_call(call, band, &dx);
        cJSON_AddStringToObject(root, "call", call);
        cJSON_AddNumberToObject(root, "dxcc", dx);
        cJSON_AddStringToObject(root, "state", NAMES[st]);
    }
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t e = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return e;
}

// POST /api/adif/delete?idx=<n>&call=<CALL> — delete ONE record (web ADIF
// viewer). The call must match the record currently at idx: the browser's
// copy of the log can be stale (a QSO may have logged since it fetched, and
// indices shift on every delete), and a bare index would then silently
// delete the wrong QSO. Mismatch = 409, viewer reloads and retries.
static esp_err_t adif_delete_handler(httpd_req_t *req)
{
    char query[96] = "", idx_s[12] = "", call_raw[24] = "", call[24] = "";
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "idx", idx_s, sizeof(idx_s)) != ESP_OK ||
        httpd_query_key_value(query, "call", call_raw, sizeof(call_raw)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "idx and call required");
        return ESP_FAIL;
    }
    // %-decode the call (portable calls carry '/', sent as %2F).
    size_t o = 0;
    for (size_t i = 0; call_raw[i] && o + 1 < sizeof(call); i++) {
        if (call_raw[i] == '%' && call_raw[i + 1] && call_raw[i + 2]) {
            char h[3] = { call_raw[i + 1], call_raw[i + 2], 0 };
            call[o++] = (char)strtol(h, NULL, 16);
            i += 2;
        } else {
            call[o++] = call_raw[i];
        }
    }
    call[o] = '\0';

    int idx = atoi(idx_s);
    char line[512], rec_call[24] = "";
    if (idx < 0 || !adif_log_get_record(idx, line, sizeof(line)) ||
        !adif_log_extract_field(line, "CALL", rec_call, sizeof(rec_call)) ||
        strcmp(rec_call, call) != 0) {
        httpd_resp_set_status(req, "409 Conflict");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"log changed - reload\"}");
    }
    bool ok = adif_log_delete_record(idx);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ok ? "{\"ok\":true}"
                                      : "{\"ok\":false,\"error\":\"delete failed\"}");
}

// POST /api/adif/edit?idx=<n>&call=<CALL>&field=<F>&value=<V> - correct ONE
// field of ONE record. Same idx+call double-check as delete, for the same
// reason: a stale browser view must not be able to edit the wrong QSO.
//
// Gyula HA3HZ found the viewer called "View / edit log" could not edit anything -
// only delete. An empty value REMOVES the field, which is the honest state for a
// report that was never exchanged.
//
// ⚠ ONLY the report fields are editable, and that boundary is the point: you may
// correct WHAT WAS EXCHANGED, never who/when/where. CALL, BAND, MODE, QSO_DATE
// and QSO_TIME are what QRZ, eQSL and LoTW match a contact on, and a LoTW record
// is signed over exactly those - letting them be retyped by hand would invite
// uploads that can never be matched, or a local log that silently disagrees with
// three remote ones. Delete and re-log is the correct route for those.
static esp_err_t adif_edit_handler(httpd_req_t *req)
{
    char query[192] = "", idx_s[12] = "", call_raw[24] = "", call[24] = "";
    /* Widened from 32 with the whitelist removal: a COMMENT or a long
     * portable callsign no longer has to fit in a report-sized buffer. Over-long
     * input is REFUSED below rather than truncated - a silently shortened
     * callsign written into someone's log is the same class of fault as the
     * silently dropped edit this whole thread is about. */
    char field[24] = "", value_raw[160] = "", value[160] = "";
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "idx", idx_s, sizeof(idx_s)) != ESP_OK ||
        httpd_query_key_value(query, "call", call_raw, sizeof(call_raw)) != ESP_OK ||
        httpd_query_key_value(query, "field", field, sizeof(field)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "idx, call and field required");
        return ESP_FAIL;
    }
    // value is optional - absent or empty means "remove this field".
    if (httpd_query_key_value(query, "value", value_raw, sizeof(value_raw)) != ESP_OK) {
        value_raw[0] = '\0';
    }
    // What may be edited, and why the line sits where it does:
    //   RST_SENT / RST_RCVD  what was exchanged.
    //   SIG_INFO             the park or summit THEY were activating, i.e. this
    //                        contact was Park-to-Park. It can only be filled in
    //                        afterwards: Don Adams WB0LQW reads the other
    //                        activator's park number off the POTA spots page on
    //                        his phone while operating and writes it down, then
    //                        enters it at home (2026-08-24). SIG rides along and
    //                        is DERIVED, never typed - see below.
    // Everything else stays uneditable for the reason it always was: CALL, BAND,
    // MODE, QSO_DATE and TIME_ON are what QRZ, eQSL and LoTW match a contact on,
    // and a LoTW record is signed over exactly those. SIG/SIG_INFO are read by
    // POTA and SOTA to credit an activation and by nothing that matches a QSO,
    // so they fall on the safe side of that same boundary.
    //   GRIDSQUARE           their locator. Falls on the same safe side: no
    //                        logbook matches a QSO on it, and it is the field
    //                        most likely to be WRONG through no fault of the
    //                        operator - a partner's grid arrives once, in their
    //                        first message, and a marginal QRP contact can
    //                        complete without it ever being heard cleanly
    //                        (Gyula HA3HZ, 2026-09-06, who was correcting them
    //                        in a Windows ADIF editor instead). #322 fixes the
    //                        cause; this fixes the records already logged.
    /* THE WHITELIST IS GONE - EVERY FIELD IS EDITABLE (operator, 2026-09-07).
     *
     * This used to refuse everything but the four "safe" fields, on the
     * reasoning quoted above: call, band, mode, date and time are what QRZ,
     * eQSL and LoTW match a contact on, so correcting them here could not
     * correct the copy those logbooks hold. That reasoning is still true and it
     * is no longer OURS to act on. The operator's decision, reversing #327:
     *
     *   "ALL fields should be editable... It is not up to us to rule what to be
     *    edited. The later matching on the various log platforms is what
     *    matters."
     *
     * Which is the right line. An operator repairing records that earlier
     * firmware logged badly (Gyula HA3HZ's whole case) may well need the
     * callsign or the date, and a logger that refuses is a logger they stop
     * using - he had already gone to a Windows ADIF editor.
     *
     * ⛔ WHAT IS STILL REFUSED IS MALFORMED BYTES, NOT UNWISE EDITS. The
     * difference matters: which field is worth changing is a judgement about
     * radio, and this file has no business making it; whether the result still
     * parses as ADIF is a property of the file, and a record that does not
     * parse can break the log for every other reader of it. So the format
     * checks below stay, and QSO_DATE/TIME_ON gain their own.
     *
     * The idx+CALL match guard is unaffected and still fires: the caller sends
     * the call the record has NOW, so renaming a callsign still cannot land on
     * the wrong record. */
    bool is_rst  = (strcmp(field, "RST_SENT") == 0 || strcmp(field, "RST_RCVD") == 0);
    bool is_ref  = (strcmp(field, "SIG_INFO") == 0);
    bool is_grid = (strcmp(field, "GRIDSQUARE") == 0);
    bool is_date = (strcmp(field, "QSO_DATE") == 0);
    bool is_time = (strcmp(field, "TIME_ON") == 0);
    /* An ADIF field name: letters, digits and underscore. Anything else would
     * be written straight into the record's tag and corrupt it. */
    for (const char *f = field; *f; f++) {
        if (!isalnum((unsigned char)*f) && *f != '_') {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                "field name may contain only letters, digits and underscore");
            return ESP_FAIL;
        }
    }
    if (!field[0]) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "field required");
        return ESP_FAIL;
    }
    if (strlen(value_raw) >= sizeof(value_raw) - 1) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            "value is too long for one ADIF field");
        return ESP_FAIL;
    }
    // %-decode both (a call can carry '/', a report a leading '+' sent as %2B).
    for (int pass = 0; pass < 2; pass++) {
        const char *src = pass ? value_raw : call_raw;
        char       *dst = pass ? value     : call;
        size_t      cap = pass ? sizeof(value) : sizeof(call);
        size_t o = 0;
        for (size_t i = 0; src[i] && o + 1 < cap; i++) {
            if (src[i] == '%' && src[i + 1] && src[i + 2]) {
                char h[3] = { src[i + 1], src[i + 2], 0 };
                dst[o++] = (char)strtol(h, NULL, 16);
                i += 2;
            } else {
                dst[o++] = src[i];
            }
        }
        dst[o] = '\0';
    }
    // A report is a signed 2-digit dB figure. Validate rather than trust: this
    // string ends up in a file uploaded to three logbooks, and the whole reason
    // the RST fields are honest now is that nothing invents their contents.
    if (is_rst && value[0]) {
        const char *v = value;
        bool okfmt = (v[0] == '+' || v[0] == '-') && isdigit((unsigned char)v[1]) &&
                     isdigit((unsigned char)v[2]) && v[3] == '\0';
        if (!okfmt) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                "report must be like -07 or +03, or empty to clear");
            return ESP_FAIL;
        }
    }
    /* YYYYMMDD and HHMM[SS], because every other reader of this file - our own
     * loader, the uploads, and whatever the operator opens it in - takes them
     * by position. A date of "yesterday" would not be an unwise edit, it would
     * be an unreadable record. Empty is allowed: clearing a field is how you
     * say it was never exchanged, and that is true of these too. */
    if (is_date && value[0]) {
        bool okfmt = (strlen(value) == 8);
        for (const char *v = value; okfmt && *v; v++)
            if (!isdigit((unsigned char)*v)) okfmt = false;
        if (okfmt) {
            int mm = (value[4] - '0') * 10 + (value[5] - '0');
            int dd = (value[6] - '0') * 10 + (value[7] - '0');
            if (mm < 1 || mm > 12 || dd < 1 || dd > 31) okfmt = false;
        }
        if (!okfmt) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                "date must be YYYYMMDD, like 20260907, or empty to clear");
            return ESP_FAIL;
        }
    }
    if (is_time && value[0]) {
        size_t n = strlen(value);
        bool okfmt = (n == 4 || n == 6);
        for (const char *v = value; okfmt && *v; v++)
            if (!isdigit((unsigned char)*v)) okfmt = false;
        if (okfmt) {
            int hh = (value[0] - '0') * 10 + (value[1] - '0');
            int mi = (value[2] - '0') * 10 + (value[3] - '0');
            if (hh > 23 || mi > 59) okfmt = false;
            if (n == 6 && ((value[4] - '0') * 10 + (value[5] - '0')) > 59) okfmt = false;
        }
        if (!okfmt) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                "time must be HHMM or HHMMSS in UTC, like 0816, or empty to clear");
            return ESP_FAIL;
        }
    }
    // A Maidenhead locator: two letters A-R, two digits, optionally two more
    // letters. Validated for the same reason as the report above - it is
    // uploaded to three logbooks and drives distance/bearing on both screens,
    // so a typo would be a wrong measurement presented as a real one, and the
    // point of allowing the edit is to REMOVE wrong grids. Uppercase field,
    // lowercase subsquare, which is the conventional rendering.
    if (is_grid && value[0]) {
        size_t n = strlen(value);
        bool okfmt = (n == 4 || n == 6);
        if (okfmt) {
            value[0] = (char)toupper((unsigned char)value[0]);
            value[1] = (char)toupper((unsigned char)value[1]);
            okfmt = value[0] >= 'A' && value[0] <= 'R' &&
                    value[1] >= 'A' && value[1] <= 'R' &&
                    isdigit((unsigned char)value[2]) && isdigit((unsigned char)value[3]);
        }
        if (okfmt && n == 6) {
            value[4] = (char)tolower((unsigned char)value[4]);
            value[5] = (char)tolower((unsigned char)value[5]);
            okfmt = value[4] >= 'a' && value[4] <= 'x' &&
                    value[5] >= 'a' && value[5] <= 'x';
        }
        if (!okfmt) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                "grid must be like JN45 or JN45bc, or empty to clear");
            return ESP_FAIL;
        }
    }
    // A reference is US-1241 (POTA), G/LD-049 (SOTA) or DLFF-0123 (WWFF):
    // letters, digits, a dash, sometimes a slash. Uppercased, because that is
    // how all three programmes write them and how POTA matches them. The dash is
    // REQUIRED on purpose - it is what separates a real reference from a typo
    // like "US1241", and this value is uploaded as a claim that a specific park
    // was worked. Same principle as never fabricating a signal report: a missing
    // reference is honest, a wrong one is not.
    if (is_ref && value[0]) {
        for (char *c = value; *c; c++) *c = (char)toupper((unsigned char)*c);
        size_t n = strlen(value);
        bool okfmt = (n >= 3 && n <= 16) && (strchr(value, '-') != NULL);
        for (size_t i = 0; okfmt && i < n; i++) {
            char c = value[i];
            okfmt = isalnum((unsigned char)c) || c == '-' || c == '/';
        }
        if (!okfmt) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                "reference must look like US-1241, G/LD-049 or DLFF-0123, or empty to clear");
            return ESP_FAIL;
        }
    }
    int idx = atoi(idx_s);
    char line[512], rec_call[24] = "";
    if (idx < 0 || !adif_log_get_record(idx, line, sizeof(line)) ||
        !adif_log_extract_field(line, "CALL", rec_call, sizeof(rec_call)) ||
        strcmp(rec_call, call) != 0) {
        httpd_resp_set_status(req, "409 Conflict");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"log changed - reload\"}");
    }
    bool ok = adif_log_set_field(idx, field, value);
    if (ok && is_ref) {
        // SIG is decided from the reference's own shape by the one function that
        // already decides it for a chase logged off a spot (net/spot_sig.c,
        // host-tested) - never typed, so it cannot end up disagreeing with the
        // reference sitting beside it. Cleared with the reference too: "POTA"
        // with no park behind it is a claim nothing can match, which is exactly
        // what this endpoint refuses to allow anywhere else.
        ok = adif_log_set_field(idx, "SIG", value[0] ? spot_sig_for_ref(value) : "");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ok ? "{\"ok\":true}"
                                      : "{\"ok\":false,\"error\":\"edit failed\"}");
}

static const httpd_uri_t uri_adif_edit = {
    .uri = "/api/adif/edit", .method = HTTP_POST, .handler = adif_edit_handler,
};

/* GET /api/rxaudio.wav - the recorded audio, exactly as the codec played it.
 *
 * Written by hand rather than through wspr_wav.c: that one writes a FILE, and
 * this streams from PSRAM straight to the socket with no copy and no SD card
 * in the path.
 *
 * GET /api/rxaudio.json returns the sample index of every gap in the same
 * window, so an artefact in the waveform can be matched to one - or shown not
 * to coincide with any, which is just as useful an answer. */
/* ?rtty=1: the RTTY decoder's I/Q input (rtty_rx_iqcap_*) as a stereo WAV,
 * I left, Q right, scaled so the largest |sample| is 30000. Development. */
static esp_err_t rtty_iq_wav(httpd_req_t *req)
{
    uint32_t n = 0; float fs = 0; bool run = false;
    const float *iq = rtty_rx_iqcap_data(&n, &fs, &run);
    if (!iq || run) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, run ? "still recording" :
            "nothing recorded - POST /api/cmd {\"action\":\"rtty\",\"iqcap\":10} first");
        return ESP_FAIL;
    }
    float mx = 1e-9f;
    for (uint32_t i = 0; i < 2 * n; i++) { float a = fabsf(iq[i]); if (a > mx) mx = a; }
    const float g = 30000.0f / mx;
    const uint32_t rate = (uint32_t)(fs + 0.5f), data_bytes = n * 4;
    uint8_t hdr[44];
    #define W32(o,v) do{ hdr[o]=(uint8_t)((v)&0xff); hdr[o+1]=(uint8_t)(((v)>>8)&0xff); hdr[o+2]=(uint8_t)(((v)>>16)&0xff); hdr[o+3]=(uint8_t)(((v)>>24)&0xff);}while(0)
    #define W16(o,v) do{ hdr[o]=(uint8_t)((v)&0xff); hdr[o+1]=(uint8_t)(((v)>>8)&0xff);}while(0)
    memcpy(hdr, "RIFF", 4); W32(4, 36 + data_bytes); memcpy(hdr + 8, "WAVEfmt ", 8); W32(16, 16); W16(20, 1);
    W16(22, 2); W32(24, rate); W32(28, rate * 4); W16(32, 4); W16(34, 16);
    memcpy(hdr + 36, "data", 4); W32(40, data_bytes);
    #undef W32
    #undef W16
    httpd_resp_set_type(req, "audio/wav");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=rtty_iq.wav");
    webserver_ws_set_paused(true);
    esp_err_t err = httpd_resp_send_chunk(req, (const char *)hdr, sizeof(hdr));
    static EXT_RAM_BSS_ATTR int16_t buf[2048];   /* PSRAM - see rtty_rx.c s_text */
    for (uint32_t off = 0; off < 2 * n && err == ESP_OK; off += 2048) {
        uint32_t len = 2 * n - off < 2048 ? 2 * n - off : 2048;
        for (uint32_t i = 0; i < len; i++) buf[i] = (int16_t)lroundf(iq[off + i] * g);
        err = httpd_resp_send_chunk(req, (const char *)buf, (ssize_t)(len * 2));
    }
    if (err != ESP_OK) { webserver_ws_set_paused(false); return ESP_FAIL; }
    httpd_resp_send_chunk(req, NULL, 0);
    webserver_ws_set_paused(false);
    return ESP_OK;
}

static esp_err_t rxaudio_wav_handler(httpd_req_t *req)
{
    {
        char q[32];
        if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK && strstr(q, "rtty=1"))
            return rtty_iq_wav(req);
    }
    uint32_t n = 0;
    const int16_t *pcm = rx_audio_cap_data(&n);
    if (!pcm || !n) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND,
            "nothing recorded - POST /api/cmd {\"action\":\"rxcap\",\"seconds\":20} first");
        return ESP_FAIL;
    }
    const uint32_t rate = DSP_SAMPLE_RATE_HZ, ch = 1, bits = 16;
    const uint32_t data_bytes = n * sizeof(int16_t);
    uint8_t hdr[44];
    #define W32(o,v) do{ hdr[o]=(uint8_t)((v)&0xff); hdr[o+1]=(uint8_t)(((v)>>8)&0xff);                          hdr[o+2]=(uint8_t)(((v)>>16)&0xff); hdr[o+3]=(uint8_t)(((v)>>24)&0xff);}while(0)
    #define W16(o,v) do{ hdr[o]=(uint8_t)((v)&0xff); hdr[o+1]=(uint8_t)(((v)>>8)&0xff);}while(0)
    memcpy(hdr, "RIFF", 4);      W32(4, 36 + data_bytes);
    memcpy(hdr + 8, "WAVEfmt ", 8); W32(16, 16); W16(20, 1);
    W16(22, ch); W32(24, rate); W32(28, rate * ch * bits / 8);
    W16(32, ch * bits / 8); W16(34, bits);
    memcpy(hdr + 36, "data", 4); W32(40, data_bytes);
    #undef W32
    #undef W16

    httpd_resp_set_type(req, "audio/wav");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=rxaudio.wav");
    webserver_ws_set_paused(true);
    esp_err_t err = httpd_resp_send_chunk(req, (const char *)hdr, sizeof(hdr));
    const uint8_t *p = (const uint8_t *)pcm;
    for (uint32_t off = 0; off < data_bytes && err == ESP_OK; off += 4096) {
        uint32_t len = (data_bytes - off < 4096) ? (data_bytes - off) : 4096;
        err = httpd_resp_send_chunk(req, (const char *)(p + off), (ssize_t)len);
    }
    /* Same rule as every other download here: do NOT cap a failed body with a
       valid terminator, or a short file looks complete. */
    if (err != ESP_OK) { webserver_ws_set_paused(false); return ESP_FAIL; }
    httpd_resp_send_chunk(req, NULL, 0);
    webserver_ws_set_paused(false);
    return ESP_OK;
}

static esp_err_t rxaudio_json_handler(httpd_req_t *req)
{
    uint32_t n = 0, cap = 0, gn = 0; bool run = false;
    rx_audio_cap_status(&n, &cap, &run);
    const uint32_t *g = rx_audio_cap_gaps(&gn);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "samples", (double)n);
    cJSON_AddNumberToObject(root, "capacity", (double)cap);
    cJSON_AddBoolToObject(root, "recording", run);
    cJSON_AddNumberToObject(root, "rate", (double)DSP_SAMPLE_RATE_HZ);
    cJSON *arr = cJSON_AddArrayToObject(root, "gap_sample");
    for (uint32_t i = 0; arr && g && i < gn; i++)
        cJSON_AddItemToArray(arr, cJSON_CreateNumber((double)g[i]));

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) { httpd_resp_send_500(req); return ESP_FAIL; }
    httpd_resp_set_type(req, "application/json");
    esp_err_t e = httpd_resp_sendstr(req, out);
    free(out);
    return e;
}

/* GET /api/slot.wav - the LAST COMPLETE SLOT exactly as the decoder saw it.
 *
 * This is the M1 corpus endpoint. The 35 FT8 references in
 * test/wav_reference are 12 kHz mono, 180000 frames, 15.0 s, named from the
 * slot's UTC second; this emits the same thing for whatever sub-mode is
 * running, so a JS8 corpus drops straight into the existing harness shape.
 *
 * ⛔ NOT /api/rxaudio.wav. That one records the codec OUTPUT at 48 kHz after
 * the AGC and the audio filters. It is the right instrument for "why does the
 * speaker click" and the wrong one for a decoder corpus, because the decoder
 * never hears it. See the note on ft8_slotcap_set_enabled().
 *
 * Arm first: POST /api/cmd {"action":"slotcap","on":true}. Unarmed it spends
 * no PSRAM and returns 404.
 *
 * The WS pause and the hold flag are both deliberate: the pause keeps the
 * 360 KB body off the same socket budget as the live frame, and the hold
 * stops the capture task overwriting the buffer mid-body. */
static esp_err_t slot_wav_handler(httpd_req_t *req)
{
    uint32_t n = 0, seq = 0; int64_t sec = 0; int peak = 0; float fpeak = 0;
    const char *proto = "";
    const int16_t *pcm = ft8_slotcap_data(&n, &sec, &peak, &proto, &seq, &fpeak);
    if (!pcm || !n) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND,
            "no slot held - POST /api/cmd {\"action\":\"slotcap\",\"on\":true} "
            "and wait for one slot");
        return ESP_FAIL;
    }
    const uint32_t rate = 12000, ch = 1, bits = 16;
    const uint32_t data_bytes = n * sizeof(int16_t);
    uint8_t hdr[44];
    #define W32(o,v) do{ hdr[o]=(uint8_t)((v)&0xff); hdr[o+1]=(uint8_t)(((v)>>8)&0xff);                          hdr[o+2]=(uint8_t)(((v)>>16)&0xff); hdr[o+3]=(uint8_t)(((v)>>24)&0xff);}while(0)
    #define W16(o,v) do{ hdr[o]=(uint8_t)((v)&0xff); hdr[o+1]=(uint8_t)(((v)>>8)&0xff);}while(0)
    memcpy(hdr, "RIFF", 4);         W32(4, 36 + data_bytes);
    memcpy(hdr + 8, "WAVEfmt ", 8); W32(16, 16); W16(20, 1);
    W16(22, ch); W32(24, rate); W32(28, rate * ch * bits / 8);
    W16(32, ch * bits / 8); W16(34, bits);
    memcpy(hdr + 36, "data", 4);    W32(40, data_bytes);
    #undef W32
    #undef W16

    /* Named the way the FT8 corpus is named - YYMMDD_HHMMSS from the slot's
     * own UTC boundary - so the downloaded file needs no renaming to sit
     * beside the existing references. */
    char fname[64];
    {
        time_t t = (time_t)sec;
        struct tm g;
        gmtime_r(&t, &g);
        snprintf(fname, sizeof(fname),
                 "attachment; filename=%02d%02d%02d_%02d%02d%02d.wav",
                 (g.tm_year + 1900) % 100, g.tm_mon + 1, g.tm_mday,
                 g.tm_hour, g.tm_min, g.tm_sec);
    }

    httpd_resp_set_type(req, "audio/wav");
    httpd_resp_set_hdr(req, "Content-Disposition", fname);
    ft8_slotcap_hold(true);
    webserver_ws_set_paused(true);
    esp_err_t err = httpd_resp_send_chunk(req, (const char *)hdr, sizeof(hdr));
    const uint8_t *p = (const uint8_t *)pcm;
    for (uint32_t off = 0; off < data_bytes && err == ESP_OK; off += 4096) {
        uint32_t len = (data_bytes - off < 4096) ? (data_bytes - off) : 4096;
        err = httpd_resp_send_chunk(req, (const char *)(p + off), (ssize_t)len);
    }
    /* Same rule as every other download here: do NOT cap a failed body with a
       valid terminator, or a short file looks complete. */
    if (err != ESP_OK) {
        webserver_ws_set_paused(false); ft8_slotcap_hold(false); return ESP_FAIL;
    }
    httpd_resp_send_chunk(req, NULL, 0);
    webserver_ws_set_paused(false);
    ft8_slotcap_hold(false);
    return ESP_OK;
}

/* GET /api/slot.json - what is held, without downloading 360 KB.
 *
 * `seq` is the whole point: a corpus loop polls this and downloads only when
 * seq changes, so it never re-fetches the same slot and never has to guess at
 * slot timing from its own clock. `peak` makes a dead or clipped capture
 * visible from the metadata alone. */
static esp_err_t slot_json_handler(httpd_req_t *req)
{
    uint32_t n = 0, seq = 0; int64_t sec = 0; int peak = 0; float fpeak = 0;
    const char *proto = "";
    const int16_t *pcm = ft8_slotcap_data(&n, &sec, &peak, &proto, &seq, &fpeak);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "armed", ft8_slotcap_enabled());
    cJSON_AddBoolToObject(root, "held", pcm && n);
    cJSON_AddNumberToObject(root, "seq", (double)seq);
    cJSON_AddNumberToObject(root, "samples", (double)n);
    cJSON_AddNumberToObject(root, "rate", 12000);
    cJSON_AddNumberToObject(root, "slot_utc", (double)sec);
    cJSON_AddNumberToObject(root, "peak", (double)peak);
    /* The decoder's own float peak, BEFORE the normalisation that the stored
     * int16 went through. Above ~2.4 (+7.5 dB) the live waterfall is clamping
     * and the corpus is easier than the board - see slotcap_take(). */
    cJSON_AddNumberToObject(root, "peak_float", (double)fpeak);
    cJSON_AddBoolToObject(root, "normalised", true);
    cJSON_AddStringToObject(root, "proto", proto ? proto : "");
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) { httpd_resp_send_500(req); return ESP_FAIL; }
    httpd_resp_set_type(req, "application/json");
    esp_err_t e = httpd_resp_sendstr(req, out);
    free(out);
    return e;
}

static const httpd_uri_t uri_slot_wav = {
    .uri = "/api/slot.wav", .method = HTTP_GET, .handler = slot_wav_handler,
};
static const httpd_uri_t uri_slot_json = {
    .uri = "/api/slot.json", .method = HTTP_GET, .handler = slot_json_handler,
};

static const httpd_uri_t uri_rxaudio_wav = {
    .uri = "/api/rxaudio.wav", .method = HTTP_GET, .handler = rxaudio_wav_handler,
};
static const httpd_uri_t uri_rxaudio_json = {
    .uri = "/api/rxaudio.json", .method = HTTP_GET, .handler = rxaudio_json_handler,
};

/* GET /api/adif/check[?activating=1] - #263, Don WB0LQW's "check my log".
 *
 * ⛔ This says what is MISSING, never that a file will be accepted. It cannot
 * see POTA's rules or their database; a confident tick that turns into a
 * rejected activation is worse than no check at all. Every string it emits is
 * phrased as a shortfall, and the web UI repeats that in as many words.
 *
 * Streams the file once and decides per record with adif_check_record(), the
 * portable function the self-test covers. Unique-callsign counting is NOT
 * duplicated here - adif_log_count_activation() already dedupes by callsign
 * (the fix for Eric's double-counted activation in v1.9.5), and having two
 * answers to "how many count" is how they come to disagree.
 */
static esp_err_t adif_check_handler(httpd_req_t *req)
{
    bool activating = false;
    {
        size_t qlen = httpd_req_get_url_query_len(req) + 1;
        if (qlen > 1 && qlen < 128) {
            char q[128], v[8] = "";
            if (httpd_req_get_url_query_str(req, q, qlen) == ESP_OK &&
                httpd_query_key_value(q, "activating", v, sizeof(v)) == ESP_OK)
                activating = (v[0] == '1' || v[0] == 't' || v[0] == 'y');
        }
    }

    cJSON *root = cJSON_CreateObject();
    if (!root) { httpd_resp_send_500(req); return ESP_FAIL; }

    /* ONE walk, shared with the Tab5's Activation modal - adif_log_check().
       This handler used to extract the fields itself; two walks is how two
       answers to "is my log ready" come to disagree. */
    adif_log_check_t res;
    adif_log_problem_t probs[20];
    adif_log_check(activating, &res, probs, (int)(sizeof(probs) / sizeof(probs[0])));

    cJSON *list = cJSON_AddArrayToObject(root, "problems");
    if (list) {
        for (int i = 0; i < res.listed; i++) {
            cJSON *e = cJSON_CreateObject();
            if (!e) break;
            cJSON_AddNumberToObject(e, "idx", probs[i].idx);
            cJSON_AddStringToObject(e, "call", probs[i].call);
            const char *why = adif_check_first_problem(probs[i].flags);
            cJSON_AddStringToObject(e, "problem", why ? why : "unknown");
            cJSON_AddItemToArray(list, e);
        }
    }

    int total = res.total, checked = res.checked, with_problems = res.with_problems;
    uint32_t all_flags = res.all_flags;
    cJSON_AddNumberToObject(root, "records", (double)total);
    cJSON_AddNumberToObject(root, "checked", (double)checked);
    cJSON_AddNumberToObject(root, "with_problems", (double)with_problems);
    cJSON_AddNumberToObject(root, "flags", (double)all_flags);
    cJSON_AddBoolToObject(root, "activating", activating);
    if (with_problems > res.listed)
        cJSON_AddNumberToObject(root, "not_listed", (double)(with_problems - res.listed));

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) { httpd_resp_send_500(req); return ESP_FAIL; }
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_sendstr(req, out);
    free(out);
    return err;
}

static const httpd_uri_t uri_adif_check = {
    .uri = "/api/adif/check", .method = HTTP_GET, .handler = adif_check_handler,
};

static const httpd_uri_t uri_adif_get = {
    .uri = "/api/adif", .method = HTTP_GET, .handler = adif_get_handler,
};
static const httpd_uri_t uri_adif_clear = {
    .uri = "/api/adif/clear", .method = HTTP_POST, .handler = adif_clear_handler,
};
// POST /api/adif/import_sd - restore the QSO log from the card's own mirror.
//
// The auto-archive has always written qso.adi TO the card and never read it
// back, so a log lost to a clean reinstall was recoverable only by moving the
// file to a PC and uploading it through the browser - and only by someone who
// knew the file was on the card at all. Gyula HA3HZ had 432 QSOs mirrored on
// the card, inside the device, and no way to reach them; he assumed the
// firmware would find them, which is a fair thing to assume of a backup.
//
// Merge semantics, so this is safe to press twice: contacts already logged are
// skipped. mark_uploaded defaults ON for the same reason it does on the upload
// path - a restored log is almost always one that was already sent onward.
static esp_err_t adif_import_sd_handler(httpd_req_t *req)
{
    char q[16] = "";
    bool mark_uploaded = true;
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        char v[4];
        if (httpd_query_key_value(q, "mark_uploaded", v, sizeof(v)) == ESP_OK)
            mark_uploaded = (v[0] != '0');
    }

    adif_import_result_t ir;
    int added = adif_log_import_from_sd(&ir);
    /* Add-only by construction - the card mirror is a backup of what the device
     * itself wrote, never a corrected file, so there is nothing here to replace
     * and the cursors mean what they normally mean. */
    if (added > 0 && mark_uploaded) adif_import_mark_uploaded();

    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);
    adif_import_add_counts(root, &ir, added);
    // A card that could not be read is a different answer from a card whose log
    // held nothing new, and the page has to be able to tell them apart.
    if (added < 0 && ir.found == 0)
        cJSON_AddStringToObject(root, "error",
            "No QSO log found on the SD card. Check a card is inserted and that "
            "it holds qmx-panadapter/qso.adi.");
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return err;
}

static const httpd_uri_t uri_adif_import_sd = {
    .uri = "/api/adif/import_sd", .method = HTTP_POST, .handler = adif_import_sd_handler,
};

static const httpd_uri_t uri_adif_import = {
    .uri = "/api/adif/import", .method = HTTP_POST, .handler = adif_import_handler,
};
static const httpd_uri_t uri_award_import = {
    .uri = "/api/award/import", .method = HTTP_POST, .handler = award_import_handler,
};
static const httpd_uri_t uri_award_get = {
    .uri = "/api/award", .method = HTTP_GET, .handler = award_get_handler,
};
static const httpd_uri_t uri_adif_delete = {
    .uri = "/api/adif/delete", .method = HTTP_POST, .handler = adif_delete_handler,
};

// POST /api/qrz_key — body is the raw API key text (no JSON wrapper, the web
// UI just sends the plain key string from a prompt()).
static esp_err_t qrz_key_handler(httpd_req_t *req)
{
    char buf[48];
    int len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (len < 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }
    buf[len] = '\0';
    settings_set_qrz_api_key(buf);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

// POST /api/qrz_upload — queues upload, returns 202 Accepted immediately.
// Client polls /api/upload_status to check results.
static esp_err_t qrz_upload_handler(httpd_req_t *req)
{
    if (!s_upload_queue) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "upload task not ready");
    }

    if (s_upload_mutex) xSemaphoreTake(s_upload_mutex, portMAX_DELAY);
    if (s_last_upload.busy) {
        if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);
        httpd_resp_set_status(req, "423 Locked");
        return httpd_resp_sendstr(req, "upload in progress");
    }
    s_last_upload.busy = true;
    s_last_upload.kind = UPLOAD_QRZ;
    s_last_upload.uploaded = 0;
    s_last_upload.failed = 0;
    s_last_upload.error[0] = '\0';
    s_last_upload.note[0] = '\0';
    if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);

    upload_request_t up = { .kind = UPLOAD_QRZ };
    if (!xQueueSend(s_upload_queue, &up, 0)) {
        if (s_upload_mutex) xSemaphoreTake(s_upload_mutex, portMAX_DELAY);
        s_last_upload.busy = false;
        if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "queue full");
    }

    httpd_resp_set_status(req, "202 Accepted");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"status\":\"uploading\"}");
}

static const httpd_uri_t uri_qrz_key = {
    .uri = "/api/qrz_key", .method = HTTP_POST, .handler = qrz_key_handler,
};
static const httpd_uri_t uri_qrz_upload = {
    .uri = "/api/qrz_upload", .method = HTTP_POST, .handler = qrz_upload_handler,
};

// POST /api/eqsl_creds — JSON body {"user":"...","pswd":"..."}. eQSL has no
// API-key scheme, so unlike QRZ this needs two fields.
static esp_err_t eqsl_creds_handler(httpd_req_t *req)
{
    char buf[160];
    int len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (len < 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }
    buf[len] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");
        return ESP_FAIL;
    }
    const char *user = cJSON_GetStringValue(cJSON_GetObjectItem(root, "user"));
    const char *pswd = cJSON_GetStringValue(cJSON_GetObjectItem(root, "pswd"));
    settings_set_eqsl_user(user);
    settings_set_eqsl_pswd(pswd);
    cJSON_Delete(root);

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

// POST /api/eqsl_upload — queues upload, returns 202 Accepted immediately.
// Client polls /api/upload_status to check results.
static esp_err_t eqsl_upload_handler(httpd_req_t *req)
{
    if (!s_upload_queue) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "upload task not ready");
    }

    if (s_upload_mutex) xSemaphoreTake(s_upload_mutex, portMAX_DELAY);
    if (s_last_upload.busy) {
        if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);
        httpd_resp_set_status(req, "423 Locked");
        return httpd_resp_sendstr(req, "upload in progress");
    }
    s_last_upload.busy = true;
    s_last_upload.kind = UPLOAD_EQSL;
    s_last_upload.uploaded = 0;
    s_last_upload.failed = 0;
    s_last_upload.error[0] = '\0';
    s_last_upload.note[0] = '\0';
    if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);

    upload_request_t up = { .kind = UPLOAD_EQSL };
    if (!xQueueSend(s_upload_queue, &up, 0)) {
        if (s_upload_mutex) xSemaphoreTake(s_upload_mutex, portMAX_DELAY);
        s_last_upload.busy = false;
        if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "queue full");
    }

    httpd_resp_set_status(req, "202 Accepted");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"status\":\"uploading\"}");
}

static const httpd_uri_t uri_eqsl_creds = {
    .uri = "/api/eqsl_creds", .method = HTTP_POST, .handler = eqsl_creds_handler,
};

// POST /api/qrz_lookup_creds — JSON body {"user":"...","pass":"..."}. QRZ's
// Callsign Lookup (XML) service has no API-key scheme, unlike the Logbook
// upload above (qrz_key_handler) — username+password only, exchanged for a
// session key by net/qrz_coords.c. Used to place net/spots.c's self-spot
// skimmers (who is hearing us on CW) at a real station position on the spot
// map instead of a country centroid.
static esp_err_t qrz_lookup_creds_handler(httpd_req_t *req)
{
    char buf[160];
    int len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (len < 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }
    buf[len] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");
        return ESP_FAIL;
    }
    const char *user = cJSON_GetStringValue(cJSON_GetObjectItem(root, "user"));
    const char *pass = cJSON_GetStringValue(cJSON_GetObjectItem(root, "pass"));
    settings_set_qrz_lookup_user(user);
    settings_set_qrz_lookup_pass(pass);
    cJSON_Delete(root);

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static const httpd_uri_t uri_qrz_lookup_creds = {
    .uri = "/api/qrz_lookup_creds", .method = HTTP_POST, .handler = qrz_lookup_creds_handler,
};

// POST /api/hamqth_creds - {"user":"...","pass":"..."}. HamQTH's free XML
// lookup, for the roster's State/province (net/state_lookup.c): it is the
// source for a US state callook.info does not answer and a Russian oblast.
static esp_err_t hamqth_creds_handler(httpd_req_t *req)
{
    char buf[160];
    int len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (len < 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }
    buf[len] = '\0';
    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");
        return ESP_FAIL;
    }
    settings_set_hamqth_user(cJSON_GetStringValue(cJSON_GetObjectItem(root, "user")));
    settings_set_hamqth_pass(cJSON_GetStringValue(cJSON_GetObjectItem(root, "pass")));
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static const httpd_uri_t uri_hamqth_creds = {
    .uri = "/api/hamqth_creds", .method = HTTP_POST, .handler = hamqth_creds_handler,
};
static const httpd_uri_t uri_eqsl_upload = {
    .uri = "/api/eqsl_upload", .method = HTTP_POST, .handler = eqsl_upload_handler,
};

// POST /api/cloudlog_creds - JSON {"url":"...","key":"...","station":"1"} (#171).
// Cloudlog/Wavelog is SELF-HOSTED, so unlike every other target the address is
// part of the credentials. Whether that address may be spoken to in plain HTTP
// is decided PER UPLOAD in cloudlog_upload.c, deliberately not here: saving a
// URL at home is not consent to send the key to it from wherever the radio
// happens to be next week.
static esp_err_t cloudlog_creds_handler(httpd_req_t *req)
{
    char buf[320];
    int len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (len < 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body");
        return ESP_FAIL;
    }
    buf[len] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");
        return ESP_FAIL;
    }
    const char *url = cJSON_GetStringValue(cJSON_GetObjectItem(root, "url"));
    const char *key = cJSON_GetStringValue(cJSON_GetObjectItem(root, "key"));
    const char *stn = cJSON_GetStringValue(cJSON_GetObjectItem(root, "station"));

    // Save-time sanity ONLY, so a typo is caught now rather than at the first
    // upload. It deliberately does not decide the http/https question.
    if (url && url[0]) {
        net_scheme_t sc; char host[80]; uint16_t port;
        if (!net_url_parse(url, &sc, host, sizeof(host), &port)) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                "URL must look like http://192.168.1.20 or https://log.example.com");
            return ESP_FAIL;
        }
    }

    settings_set_cloudlog_url(url);
    settings_set_cloudlog_key(key);
    settings_set_cloudlog_station(stn);
    // A new server or key describes a DIFFERENT logbook, so the old cursor is
    // meaningless - start again. Cloudlog dedupes server-side, so the re-send
    // costs time and nothing else.
    settings_set_cloudlog_uploaded_n(0);
    cJSON_Delete(root);

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

// POST /api/cloudlog_upload - queues the upload, returns 202 immediately.
static esp_err_t cloudlog_upload_handler(httpd_req_t *req)
{
    if (!s_upload_queue)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "upload task not ready");

    if (s_upload_mutex) xSemaphoreTake(s_upload_mutex, portMAX_DELAY);
    if (s_last_upload.busy) {
        if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);
        httpd_resp_set_status(req, "423 Locked");
        return httpd_resp_sendstr(req, "upload in progress");
    }
    s_last_upload.busy = true;
    s_last_upload.kind = UPLOAD_CLOUDLOG;
    s_last_upload.uploaded = 0;
    s_last_upload.failed = 0;
    s_last_upload.error[0] = '\0';
    s_last_upload.note[0] = '\0';
    if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);

    upload_request_t up = { .kind = UPLOAD_CLOUDLOG };
    if (!xQueueSend(s_upload_queue, &up, 0)) {
        if (s_upload_mutex) xSemaphoreTake(s_upload_mutex, portMAX_DELAY);
        s_last_upload.busy = false;
        if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "queue full");
    }

    httpd_resp_set_status(req, "202 Accepted");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"status\":\"uploading\"}");
}

static const httpd_uri_t uri_cloudlog_creds = {
    .uri = "/api/cloudlog_creds", .method = HTTP_POST, .handler = cloudlog_creds_handler,
};
static const httpd_uri_t uri_cloudlog_upload = {
    .uri = "/api/cloudlog_upload", .method = HTTP_POST, .handler = cloudlog_upload_handler,
};

// POST /api/lotw_cert — JSON {"cert":"<b64 DER>","key":"<b64 PKCS#8 DER>",
// "dxcc":"221","cqz":"14","ituz":"18"}. The browser parsed the user's .p12
// with forge.js and sends only the extracted DER - the p12 passphrase never
// reaches the device. cert+key go to SPIFFS, station fields to NVS.
static esp_err_t lotw_cert_handler(httpd_req_t *req)
{
    int total = req->content_len;
    if (total <= 0 || total > 16384) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad/empty body");
        return ESP_FAIL;
    }
    char *body = heap_caps_malloc(total + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!body) return httpd_resp_send_500(req);
    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, body + got, total - got);
        if (r <= 0) { free(body); httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "recv failed"); return ESP_FAIL; }
        got += r;
    }
    body[got] = '\0';

    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");
        return ESP_FAIL;
    }
    const char *cert = cJSON_GetStringValue(cJSON_GetObjectItem(root, "cert"));
    const char *key  = cJSON_GetStringValue(cJSON_GetObjectItem(root, "key"));
    const char *dxcc = cJSON_GetStringValue(cJSON_GetObjectItem(root, "dxcc"));
    const char *cqz  = cJSON_GetStringValue(cJSON_GetObjectItem(root, "cqz"));
    const char *ituz = cJSON_GetStringValue(cJSON_GetObjectItem(root, "ituz"));
    // US subdivision - only meaningful for US stations, omitted by everyone
    // else. Without them a US operator's QSOs earn no WAS/county credit.
    const char *state  = cJSON_GetStringValue(cJSON_GetObjectItem(root, "state"));
    const char *county = cJSON_GetStringValue(cJSON_GetObjectItem(root, "county"));
    bool ok = true;
    if (cert && key && cert[0] && key[0]) {
        // Is this actually a DIFFERENT certificate? The setup page is the only
        // place the station-location fields live, and re-running it needs the
        // .p12 picked again - so adding a state/county to an existing setup
        // re-submits the SAME cert. Rewinding on that would re-sign and re-send
        // the entire log for a two-field edit, which is why the comparison
        // exists rather than rewinding unconditionally.
        char *prev = lotw_read_cert_b64();
        bool cert_changed = (prev == NULL) || (strcmp(prev, cert) != 0);
        free(prev);

        ok = lotw_store_cert_b64(cert) == ESP_OK &&
             lotw_store_key_b64(key) == ESP_OK;
        // A NEW certificate means everything previously uploaded was signed
        // with a different key - rewind the cursor so the whole log is
        // re-signed and re-sent. LoTW discards records whose cert it can't
        // validate (field-hit 2026-07-14: a leftover bench test cert
        // "uploaded" 22 QSOs that LoTW's processing would silently drop,
        // then the advanced cursor blocked re-upload with the real cert),
        // and genuine re-sends after a cert renewal are just harmless
        // server-side duplicates.
        if (ok && cert_changed) {
            settings_set_lotw_uploaded_n(0);
            ESP_LOGI(TAG, "LoTW cert changed - upload cursor rewound to 0");
        } else if (ok) {
            ESP_LOGI(TAG, "LoTW cert unchanged - upload cursor left alone");
        }
    }
    if (dxcc)   settings_set_lotw_dxcc(dxcc);
    if (cqz)    settings_set_lotw_cqz(cqz);
    if (ituz)   settings_set_lotw_ituz(ituz);
    // Only apply when NON-EMPTY. The form doesn't pre-fill (nor do dxcc/cqz/
    // ituz), and Ctrl-click re-runs this whole flow for a cert renewal ~every
    // 3 years - so an empty box here means "I didn't retype it", not "clear
    // it". Wiping the state silently costs the operator WAS/county credit from
    // then on, which is exactly the failure this feature exists to fix. Clear
    // them deliberately via a config import (lotw_state = ) if ever needed.
    if (state  && state[0])  settings_set_lotw_state(state);
    if (county && county[0]) settings_set_lotw_county(county);
    cJSON_Delete(root);

    if (!ok) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "store failed");
    // Freshly imported cert/key -> re-mirror them to the SD backup (if a card
    // is in). The NVS dxcc/cqz/ituz above already dirty the config mirror.
    sd_archive_mark_lotw_dirty();
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

// POST /api/lotw_upload — queues upload, returns 202 Accepted immediately.
static esp_err_t lotw_upload_handler(httpd_req_t *req)
{
    if (!s_upload_queue) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "upload task not ready");
    }

    if (s_upload_mutex) xSemaphoreTake(s_upload_mutex, portMAX_DELAY);
    if (s_last_upload.busy) {
        if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);
        httpd_resp_set_status(req, "423 Locked");
        return httpd_resp_sendstr(req, "upload in progress");
    }
    s_last_upload.busy = true;
    s_last_upload.kind = UPLOAD_LOTW;
    s_last_upload.uploaded = 0;
    s_last_upload.failed = 0;
    s_last_upload.error[0] = '\0';
    s_last_upload.note[0] = '\0';
    if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);

    upload_request_t up = { .kind = UPLOAD_LOTW };
    if (!xQueueSend(s_upload_queue, &up, 0)) {
        if (s_upload_mutex) xSemaphoreTake(s_upload_mutex, portMAX_DELAY);
        s_last_upload.busy = false;
        if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "queue full");
    }

    httpd_resp_set_status(req, "202 Accepted");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"status\":\"uploading\"}");
}

// GET /api/lotw_tq8 — the full ADIF log signed into one downloadable .tq8
// (all records, regardless of the upload cursor). Doubles as the offline
// verification path: gunzip on a PC must yield a well-formed TQ8, and the
// file can be hand-uploaded at lotw.arrl.org/lotw/upload.
static esp_err_t lotw_tq8_handler(httpd_req_t *req)
{
    int consumed = 0, nsigned = 0;
    size_t gz_len = 0;
    char err[120] = "";
    uint8_t *gz = lotw_build_tq8_gz(0, adif_log_count(),
                                    &consumed, &nsigned, &gz_len,
                                    err, sizeof err);
    if (!gz) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, err[0] ? err : "no signable QSOs");
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"qmx_panadapter.tq8\"");
    esp_err_t rc = httpd_resp_send(req, (const char *)gz, (ssize_t)gz_len);
    free(gz);
    return rc;
}

// GET /forge.min.js — embedded pre-gzipped node-forge for the p12 import.
static esp_err_t forge_js_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/javascript");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=86400");
    return httpd_resp_send(req, (const char *)forge_js_gz_start,
                           forge_js_gz_end - forge_js_gz_start);
}

// GET /rnnoise.wasm - T18 web noise reduction. RNNoise v0.1.1 built by
// tools/build_rnnoise_wasm.sh, pre-gzipped. The browser runs it; the Tab5 only
// stores it, and the page fetches it only when NR is first switched on.
extern const uint8_t rnnoise_wasm_gz_start[] asm("_binary_rnnoise_wasm_gz_start");
extern const uint8_t rnnoise_wasm_gz_end[]   asm("_binary_rnnoise_wasm_gz_end");
static esp_err_t rnnoise_wasm_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/wasm");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=86400");
    return httpd_resp_send(req, (const char *)rnnoise_wasm_gz_start,
                           rnnoise_wasm_gz_end - rnnoise_wasm_gz_start);
}
static const httpd_uri_t uri_rnnoise_wasm = {
    .uri = "/rnnoise.wasm", .method = HTTP_GET, .handler = rnnoise_wasm_handler,
};

static const httpd_uri_t uri_lotw_cert = {
    .uri = "/api/lotw_cert", .method = HTTP_POST, .handler = lotw_cert_handler,
};
static const httpd_uri_t uri_lotw_upload = {
    .uri = "/api/lotw_upload", .method = HTTP_POST, .handler = lotw_upload_handler,
};
static const httpd_uri_t uri_lotw_tq8 = {
    .uri = "/api/lotw_tq8", .method = HTTP_GET, .handler = lotw_tq8_handler,
};
static const httpd_uri_t uri_forge_js = {
    .uri = "/forge.min.js", .method = HTTP_GET, .handler = forge_js_handler,
};

// GET /api/config — download all settings + memory channels as an editable
// INI text file (qmx-config.txt). Includes secrets (wifi_pass/qrz/eqsl) so it
// works as a full backup; the file is the user's to keep private.
static esp_err_t config_get_handler(httpd_req_t *req)
{
    size_t len = 0;
    char *body = config_io_export(&len);
    if (!body) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=qmx-config.txt");
    esp_err_t err = httpd_resp_send(req, body, len);
    free(body);
    return err;
}

// POST /api/config — upload an INI config file; merge it into NVS.
static esp_err_t config_post_handler(httpd_req_t *req)
{
    int total = req->content_len;
    if (total <= 0 || total > 32768) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad/empty body");
        return ESP_FAIL;
    }
    char *body = heap_caps_malloc(total + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!body) return httpd_resp_send_500(req);
    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, body + got, total - got);
        if (r <= 0) { free(body); httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "recv failed"); return ESP_FAIL; }
        got += r;
    }
    body[got] = '\0';

    int applied = config_io_import(body);   // mutates body in place
    free(body);

    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);
    cJSON_AddNumberToObject(root, "applied", applied);
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return err;
}

static const httpd_uri_t uri_pic = {
    .uri = "/api/pic", .method = HTTP_GET, .handler = web_pic_get_handler,
};
static const httpd_uri_t uri_pic_upload = {
    .uri = "/api/pic_upload", .method = HTTP_POST, .handler = web_pic_upload_handler,
};
/* F17b: GET downloads slot ?slot=1..4, POST stores a WAV in it. */
static int voice_slot_arg(httpd_req_t *req)
{
    char q[24], v[4];
    if (httpd_req_get_url_query_str(req, q, sizeof q) != ESP_OK ||
        httpd_query_key_value(q, "slot", v, sizeof v) != ESP_OK) return -1;
    int n = atoi(v) - 1;
    return (n >= 0 && n < VOICE_SLOTS) ? n : -1;
}

static esp_err_t voice_get_handler(httpd_req_t *req)
{
    const int slot = voice_slot_arg(req);
    char path[64];
    voice_tx_path(slot < 0 ? 0 : slot, path, sizeof path);
    FILE *f = slot < 0 ? NULL : fopen(path, "rb");
    if (!f) return httpd_resp_send_404(req);
    char *buf = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
    httpd_resp_set_type(req, "audio/wav");
    size_t n;
    esp_err_t e = buf ? ESP_OK : ESP_ERR_NO_MEM;
    while (e == ESP_OK && (n = fread(buf, 1, 4096, f)) > 0) e = httpd_resp_send_chunk(req, buf, n);
    fclose(f);
    free(buf);
    if (e == ESP_OK) e = httpd_resp_send_chunk(req, NULL, 0);
    return e;
}

static esp_err_t voice_post_handler(httpd_req_t *req)
{
    const int slot = voice_slot_arg(req);
    const size_t len = req->content_len;
    uint8_t *b = slot >= 0 && len >= 44 && len <= VOICE_MAX_BYTES
                 ? heap_caps_malloc(len, MALLOC_CAP_SPIRAM) : NULL;
    size_t got = 0;
    while (b && got < len) {
        const int n = httpd_req_recv(req, (char *)b + got, len - got);
        if (n <= 0) break;
        got += n;
    }
    const bool ok = b && got == len && voice_tx_store(slot, b, len);
    free(b);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ok ? "{\"ok\":true}"
                  : "{\"ok\":false,\"error\":\"not stored (is there a microSD card?)\"}");
}

#ifdef QMX_CW_DEEP
/* F05 test feed: POST /api/cw_deep_feed?op=start|stop, or op=feed with a raw body of
 * int16 little-endian samples at 3200 Hz (tone at 800 Hz). Reply: {"ok","text","run_ms"},
 * the text the decoder committed during this call. A feed of N s of audio blocks for
 * about 3 s per second of audio (measured run time of one model run). Keys nothing. */
static esp_err_t cw_deep_feed_handler(httpd_req_t *req)
{
    char q[48] = "", op[12] = "";
    if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK) httpd_query_key_value(q, "op", op, sizeof op);
    if (!strcmp(op, "dump")) {
        const size_t dn = 800 * 3 + 400 * 42 * 4;   /* float32 logits */
        signed char *d = heap_caps_malloc(dn, MALLOC_CAP_SPIRAM);
        if (!d || !cw_deep_dump(d, d + 800 * 3)) { free(d); return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no run"); }
        httpd_resp_set_type(req, "application/octet-stream");
        esp_err_t er = httpd_resp_send(req, (const char *)d, dn);
        free(d);
        return er;
    }
    if (!strcmp(op, "iqrec")) {   /* start recording: &s=<seconds> */
        char sv[8] = "";
        if (q[0]) httpd_query_key_value(q, "s", sv, sizeof sv);
        bool r = cw_deep_iq_rec_start(atoi(sv));
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, r ? "{\"ok\":true}" : "{\"ok\":false}");
    }
    if (!strcmp(op, "iqget")) {   /* raw int16 LE, 3200 Hz; header X-Active says if still recording */
        uint32_t n = 0;
        const int16_t *p = cw_deep_iq_rec_get(&n);
        httpd_resp_set_type(req, "application/octet-stream");
        httpd_resp_set_hdr(req, "X-Active", cw_deep_iq_rec_active() ? "1" : "0");
        return httpd_resp_send(req, (const char *)p, p ? n * 2 : 0);
    }
    if (!strcmp(op, "qmx")) {
        /* The QMX's own decoded text (TB; poll, runs while the CW page is shown), for the
         * side-by-side comparison with DeepCW. clear=1 empties the scrollback first. */
        char cl[4] = "";
        if (q[0]) httpd_query_key_value(q, "clear", cl, sizeof cl);
        if (cl[0] == '1') cw_decode_clear();
        char *t = heap_caps_malloc(1024, MALLOC_CAP_SPIRAM);
        if (!t) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
        cw_decode_snapshot(t, 1024);
        for (char *c = t; *c; c++) if (*c == '"' || *c == '\\' || (unsigned char)*c < 32) *c = '?';
        char *b = heap_caps_malloc(1100, MALLOC_CAP_SPIRAM);
        if (!b) { free(t); return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory"); }
        snprintf(b, 1100, "{\"ok\":true,\"text\":\"%s\",\"total\":%u}", t, cw_decode_total());
        httpd_resp_set_type(req, "application/json");
        esp_err_t er = httpd_resp_sendstr(req, b);
        free(t); free(b);
        return er;
    }
    bool ok = false;
    char text[200] = "";
    if (!strcmp(op, "start")) {
        ok = cw_deep_start();
    } else if (!strcmp(op, "stop")) {
        cw_deep_stop(); ok = true;
    } else if (!strcmp(op, "flush") && cw_deep_running()) {
        cw_deep_flush(); cw_deep_take(text, sizeof text); ok = true;
    } else if (!strcmp(op, "take") && cw_deep_running()) {
        cw_deep_take(text, sizeof text); ok = true;
    } else if (!strcmp(op, "feed") && cw_deep_running()) {
        const size_t len = req->content_len & ~(size_t)1;
        int16_t *b = len >= 2 && len <= 128 * 1024 ? heap_caps_malloc(len, MALLOC_CAP_SPIRAM) : NULL;
        float *f = b ? heap_caps_malloc((len / 2) * sizeof(float), MALLOC_CAP_SPIRAM) : NULL;
        size_t got = 0;
        while (f && got < len) {
            const int n = httpd_req_recv(req, (char *)b + got, len - got);
            if (n <= 0) break;
            got += n;
        }
        if (f && got == len) {
            for (size_t i = 0; i < len / 2; i++) f[i] = b[i] / 32768.0f;
            cw_deep_feed(f, len / 2);
            cw_deep_take(text, sizeof text);
            ok = true;
        }
        free(b); free(f);
    }
    for (char *c = text; *c; c++) if (*c == '"' || *c == '\\' || (unsigned char)*c < 32) *c = '?';
    char body[300];
    snprintf(body, sizeof body, "{\"ok\":%s,\"text\":\"%s\",\"run_ms\":%d}",
             ok ? "true" : "false", text, cw_deep_last_run_ms());
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, body);
}

static const httpd_uri_t uri_cw_deep_feed = {
    .uri = "/api/cw_deep_feed", .method = HTTP_POST, .handler = cw_deep_feed_handler,
};

#endif

static const httpd_uri_t uri_voice_get = {
    .uri = "/api/voice", .method = HTTP_GET, .handler = voice_get_handler,
};
static const httpd_uri_t uri_voice_post = {
    .uri = "/api/voice", .method = HTTP_POST, .handler = voice_post_handler,
};
static const httpd_uri_t uri_config_get = {
    .uri = "/api/config", .method = HTTP_GET, .handler = config_get_handler,
};
static const httpd_uri_t uri_config_post = {
    .uri = "/api/config", .method = HTTP_POST, .handler = config_post_handler,
};

static const httpd_uri_t uri_root = {
    .uri = "/", .method = HTTP_GET, .handler = root_handler,
};
static const httpd_uri_t uri_status = {
    .uri = "/api/status", .method = HTTP_GET, .handler = status_handler,
};
static const httpd_uri_t uri_cmd = {
    .uri = "/api/cmd", .method = HTTP_POST, .handler = cmd_handler,
};
static const httpd_uri_t uri_ss_bmp = {
    .uri = "/ss.bmp", .method = HTTP_GET, .handler = ss_bmp_handler,
};
static const httpd_uri_t uri_log = {
    .uri = "/api/log", .method = HTTP_GET, .handler = log_handler,
};
static const httpd_uri_t uri_log_saved = {
    .uri = "/api/log/saved", .method = HTTP_GET, .handler = saved_log_handler,
};

/* GET /api/gps - the GPS status page, as the GLASS composes it.
 *
 * ⭐ THE DEVICE RENDERS THE PAGE, THE BROWSER ONLY PAINTS IT. The 80x24 grid
 * comes out of the same gps_page_compose() that ui/gps_status_view.c draws, so
 * the web page cannot drift from the Tab5 page: there is one layout, not two.
 * Sending raw satellite data and laying it out in JavaScript would have been a
 * second implementation of a layout whose whole point (2026-10-08) is to look
 * like the radio's own "Hardware tests | GPS viewer".
 *
 * The markers and the satellite rows come separately because they are COLOURED
 * and the table SCROLLS - exactly as on the glass, and for the same reason: a
 * receiver routinely sees twenty satellites and the grid has room for twelve.
 * The cells they occupy are already blanked in `lines`.
 *
 * `src` is "none" when no GNSS receiver is disciplining the clock. The browser
 * then says so instead of drawing a page of dashes, which reads as a receiver
 * that has failed rather than as no receiver at all - the same rule the tap on
 * the glass follows.
 *
 * `src` is "qmx" when the radio's own receiver is the source. It reports
 * position and time over CAT and nothing else, so there is no page to draw:
 * the glass hands that case to the radio's own viewer, and the browser sends
 * the operator to Radio menus for the same reason.
 */
typedef struct {
    unit_gps_info_t   info;
    char              lines[GPS_PAGE_ROWS][GPS_PAGE_COLS + 1];
    gps_page_marker_t marks[GPS_PAGE_MAX_MARKERS];
    gps_page_satrow_t satrows[UNIT_GPS_MAX_SATS];
} gps_api_scratch_t;

static esp_err_t gps_get_handler(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);

    gps_page_src_t src;
    bool have = gps_status_source(&src);

    cJSON_AddStringToObject(root, "src",
        !have ? "none" : (src == GPS_PAGE_SRC_QMX ? "qmx" : "module"));
    cJSON_AddNumberToObject(root, "cols", GPS_PAGE_COLS);
    cJSON_AddNumberToObject(root, "rows", GPS_PAGE_ROWS);
    cJSON_AddNumberToObject(root, "table_row0", GPS_PAGE_TABLE_ROW0);

    if (have && src == GPS_PAGE_SRC_MODULE) {
        /* ⛔ ~4.3 kB of scratch, and it may go NEITHER in .bss NOR on this
         * stack. Internal .bss comes out of the DMA pool and stopped the SD
         * card mounting (2026-10-08); 4 kB on the HTTPD stack is the stack
         * protection fault that crashed this same task the same evening. See
         * the identical note in ui/gps_status_view.c. PSRAM, for the length of
         * one request. */
        gps_api_scratch_t *sc = heap_caps_malloc(sizeof(*sc),
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!sc) {
            cJSON_Delete(root);
            return httpd_resp_send_500(req);
        }
        int n_marks = 0;
        unit_gps_get_info(&sc->info);
        gps_page_compose(&sc->info, src, sc->lines, sc->marks, &n_marks);

        cJSON_AddStringToObject(root, "title",
                                gps_page_title(src, unit_gps_rx_gpio()));

        /* ⭐ THE ELEVATION RINGS AS GEOMETRY, NOT CHARACTERS. Three attempts
         * to draw them in the grid were rejected on the glass; the browser
         * draws a real thin faint-grey oval from these instead. Cell units,
         * because that is the coordinate system the grid and the browser
         * share - the page converts with its own measured cell size. Same
         * numbers the Tab5 draws, from the same gps_page_rings(). */
        {
            gps_page_ring_t rg[GPS_PAGE_MAX_RINGS];
            int nr = gps_page_rings(rg, GPS_PAGE_MAX_RINGS);
            cJSON *arr = cJSON_AddArrayToObject(root, "rings");
            for (int i = 0; arr && i < nr; i++) {
                cJSON *o = cJSON_CreateObject();
                if (!o) break;
                cJSON_AddNumberToObject(o, "cx", rg[i].cx);
                cJSON_AddNumberToObject(o, "cy", rg[i].cy);
                cJSON_AddNumberToObject(o, "rx", rg[i].rx);
                cJSON_AddNumberToObject(o, "ry", rg[i].ry);
                cJSON_AddNumberToObject(o, "elev", rg[i].elev_deg);
                cJSON_AddItemToArray(arr, o);
            }
        }

        /* ⛔ THE N-S AND E-W AXES, and they belong HERE - in the handler the
         * sky plot actually polls.
         *
         * This block existed and was correct, but it had been written into
         * add_ft8_tx_status() in the /api/status handler instead: it put
         * "axes" on the STATUS root, and only while the FT8 screen was up.
         * The GPS modal polls /api/gps, so the key was never in the response
         * it reads and the plot drew rings with no bearing reference.
         * Measured 2026-10-11: "axes" present in /api/status on the FT8
         * screen, absent on the panadapter, absent from /api/gps always.
         * The browser painter (gpsDrawRings) had always iterated j.axes and
         * needed no change - which is why this read as a missing feature
         * rather than as a misplaced twenty lines.
         *
         * Same source and same cell units as the rings above, so the browser
         * and the glass cannot disagree about where north is. The browser
         * draws them UNDER the text, as the glass does: a line through the
         * plot crosses satellites, and the satellite is what he reads. */
        {
            gps_page_axis_t ax[GPS_PAGE_MAX_AXES];
            int na = gps_page_axes(ax, GPS_PAGE_MAX_AXES);
            cJSON *arr2 = cJSON_AddArrayToObject(root, "axes");
            for (int i = 0; arr2 && i < na; i++) {
                cJSON *o = cJSON_CreateObject();
                if (!o) break;
                cJSON_AddNumberToObject(o, "x0", ax[i].x0);
                cJSON_AddNumberToObject(o, "y0", ax[i].y0);
                cJSON_AddNumberToObject(o, "x1", ax[i].x1);
                cJSON_AddNumberToObject(o, "y1", ax[i].y1);
                cJSON_AddItemToArray(arr2, o);
            }
        }

        cJSON *lines = cJSON_AddArrayToObject(root, "lines");
        for (int r = 0; lines && r < GPS_PAGE_ROWS; r++) {
            /* Trailing blanks trimmed - the browser pads with CSS, and 24 rows
             * of 80 columns is 2 kB of spaces on a link where the page load is
             * already the slow part. */
            int e = GPS_PAGE_COLS;
            while (e > 0 && sc->lines[r][e - 1] == ' ') e--;
            sc->lines[r][e] = '\0';
            cJSON_AddItemToArray(lines, cJSON_CreateString(sc->lines[r]));
        }

        cJSON *marks = cJSON_AddArrayToObject(root, "marks");
        for (int i = 0; marks && i < n_marks; i++) {
            cJSON *m = cJSON_CreateObject();
            if (!m) break;
            cJSON_AddNumberToObject(m, "row", sc->marks[i].row);
            cJSON_AddNumberToObject(m, "col", sc->marks[i].col);
            cJSON_AddStringToObject(m, "text", sc->marks[i].text);
            cJSON_AddNumberToObject(m, "snr", sc->marks[i].snr_db);
            cJSON_AddBoolToObject  (m, "used", sc->marks[i].used);
            cJSON_AddBoolToObject  (m, "compass", sc->marks[i].compass);
            /* The colour the GLASS would use, resolved here. The browser must
             * not own a second copy of the SNR thresholds: one satellite green
             * in the plot and amber in the list is precisely the bug
             * gps_page_snr_colour() exists to prevent. */
            char col[8];
            snprintf(col, sizeof(col), "#%06lx",
                     (unsigned long)(sc->marks[i].compass
                         ? 0x5B8DEFu
                         : gps_page_snr_colour(sc->marks[i].snr_db)) & 0xFFFFFFu);
            cJSON_AddStringToObject(m, "colour", col);
            cJSON_AddItemToArray(marks, m);
        }

        int n_rows = gps_page_sat_rows(&sc->info, sc->satrows, UNIT_GPS_MAX_SATS);
        cJSON *sats = cJSON_AddArrayToObject(root, "sats");
        for (int i = 0; sats && i < n_rows; i++) {
            cJSON *o = cJSON_CreateObject();
            if (!o) break;
            cJSON_AddStringToObject(o, "text", sc->satrows[i].text);
            cJSON_AddNumberToObject(o, "snr",  sc->satrows[i].snr_db);
            cJSON_AddBoolToObject  (o, "used", sc->satrows[i].used);
            char col[8];
            snprintf(col, sizeof(col), "#%06lx",
                     (unsigned long)gps_page_snr_colour(sc->satrows[i].snr_db) & 0xFFFFFFu);
            cJSON_AddStringToObject(o, "colour", col);
            cJSON_AddItemToArray(sats, o);
        }
        heap_caps_free(sc);
    }

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return err;
}

static const httpd_uri_t uri_gps = {
    .uri = "/api/gps", .method = HTTP_GET, .handler = gps_get_handler,
};

/* GET /api/js8 - the JS8 conversation pane, as the GLASS composes it.
 *
 * ⭐ Same rule as /api/gps: js8_page_render() draws the grid, here and on the
 * Tab5, and the browser only paints it. The JS8 screen's own layout notes -
 * newest at the TOP, age not a wall clock, the flag column first so live and
 * truncated marks line up down the left edge - are decisions that belong in
 * one place, and that place is js8_page.c.
 *
 * `row_msg` rides along because A MESSAGE CAN WRAP ONTO SEVERAL ROWS: a tap at
 * row r cannot be turned into a message by arithmetic, which is exactly why
 * the glass asks for the map rather than computing it. The browser needs it
 * for the same reason - the operator taps a row, not a message index.
 *
 * `mode` is the device's own word for what is running. When it is not JS8
 * there is no conversation, and the browser says so rather than drawing an
 * empty grid that reads as a decoder with nothing to show.
 */
static esp_err_t js8_get_handler(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);

    bool is_js8 = (ft8_op_mode_get() == FT8_OP_MODE_JS8);
    cJSON_AddStringToObject(root, "mode", is_js8 ? "js8" : "other");
    cJSON_AddNumberToObject(root, "cols", JS8_PAGE_COLS);
    cJSON_AddNumberToObject(root, "rows", JS8_PAGE_ROWS);

    if (is_js8) {
        /* ⛔ PSRAM, not .bss and not this stack. The grid plus the message
         * snapshot is about 4 kB; internal .bss comes out of the DMA pool and
         * 4 kB on the HTTPD stack is the stack-protection fault this task
         * already took once. Same note as gps_get_handler(). */
        typedef struct {
            char           lines[JS8_PAGE_ROWS][JS8_PAGE_COLS + 1];
            int            row_msg[JS8_PAGE_ROWS];
            js8_chat_msg_t msgs[JS8_CHAT_MAX_MSGS];
        } js8_api_scratch_t;

        js8_api_scratch_t *sc = heap_caps_malloc(sizeof(*sc),
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!sc) { cJSON_Delete(root); return httpd_resp_send_500(req); }

        /* The same filtered copy the glass draws - one selection, one list,
         * both surfaces. See js8_chat_copy(). */
        char sel[FT8_CALL_MAX_LEN];
        js8_target_get(sel, sizeof(sel));
        int have = js8_chat_copy(sel, sc->msgs, JS8_CHAT_MAX_MSGS);

        /* AGE is measured against the CALLER's clock - js8_page.c has none,
         * and the glass passes the same system time. */
        int64_t now_utc = (int64_t)time(NULL);
        /* The same grid the glass draws, including the submode mark in
         * column 1 - one renderer, both surfaces. See js8_page.h. */
        int used = js8_page_render(sc->msgs, have, now_utc,
                                   sc->lines, sc->row_msg);

        cJSON_AddNumberToObject(root, "used", used);
        cJSON_AddNumberToObject(root, "count", have);

        /* ⭐ MY OWN CALLSIGN, UPPER CASED, so the page can mark the lines
         * that name me. Ryan KK6DZB, 2026-10-14: "Hight light your call sign
         * if someone responds to you. (cant tell who is responding to CQ with
         * out reading through a large list of HB)". Served rather than read
         * from the settings form, because the JS8 pane polls /api/js8 and
         * nothing else, and a callsign fetched on a different schedule is a
         * second source of truth. Empty when none is set. */
        {
            SETTINGS_ON_HEAP(qs);
            settings_load_all(qs);
            char me[FT8_CALL_MAX_LEN] = {0};
            for (size_t i = 0; i < sizeof(me) - 1 && qs->my_callsign[i]; i++)
                me[i] = (char)toupper((unsigned char)qs->my_callsign[i]);
            cJSON_AddStringToObject(root, "me", me);
        }

        cJSON *lines = cJSON_AddArrayToObject(root, "lines");
        for (int r = 0; lines && r < JS8_PAGE_ROWS; r++) {
            int e = JS8_PAGE_COLS;
            while (e > 0 && sc->lines[r][e - 1] == ' ') e--;
            sc->lines[r][e] = 0;
            cJSON_AddItemToArray(lines, cJSON_CreateString(sc->lines[r]));
        }
        cJSON *rmap = cJSON_AddArrayToObject(root, "row_msg");
        for (int r = 0; rmap && r < JS8_PAGE_ROWS; r++)
            cJSON_AddItemToArray(rmap, cJSON_CreateNumber(sc->row_msg[r]));

        /* The senders, indexed the same way row_msg points, so a tap can name
         * the station it would target without a second request. */
        cJSON *who = cJSON_AddArrayToObject(root, "senders");
        for (int i = 0; who && i < have; i++)
            cJSON_AddItemToArray(who, cJSON_CreateString(sc->msgs[i].sender));

        /* The band each message was heard on, indexed the same way `senders`
         * and `row_msg` are. The rendered `lines` carry it too, but a client
         * that wants to GROUP by band must not have to parse a text grid. */
        cJSON *bands = cJSON_AddArrayToObject(root, "bands");
        for (int i = 0; bands && i < have; i++)
            cJSON_AddItemToArray(bands, cJSON_CreateString(sc->msgs[i].band));

        /* The submode each message was heard on, indexed the same way. The
         * rendered `lines` carry the one-character mark in column 1, which is
         * what the operator reads; this is the full name, for a client that
         * wants to filter rather than parse a text grid. T132. */
        cJSON *subs = cJSON_AddArrayToObject(root, "submodes");
        for (int i = 0; subs && i < have; i++)
            cJSON_AddItemToArray(subs, cJSON_CreateString(
                ftx_protocol_label((ftx_protocol_t)sc->msgs[i].proto)));

        heap_caps_free(sc);
    }

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return err;
}

static const httpd_uri_t uri_js8 = {
    .uri = "/api/js8", .method = HTTP_GET, .handler = js8_get_handler,
};

// GET /api/upload_status — check result of last QRZ or eQSL upload
static esp_err_t upload_status_handler(httpd_req_t *req)
{
    if (s_upload_mutex) xSemaphoreTake(s_upload_mutex, portMAX_DELAY);
    cJSON *root = cJSON_CreateObject();
    if (!root) {
        if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);
        return httpd_resp_send_500(req);
    }

    cJSON_AddBoolToObject(root, "busy", s_last_upload.busy);
    if (!s_last_upload.busy && s_last_upload.kind != UPLOAD_NONE) {
        cJSON_AddStringToObject(root, "kind",
            s_last_upload.kind == UPLOAD_QRZ  ? "qrz" :
            s_last_upload.kind == UPLOAD_LOTW ? "lotw" :
            s_last_upload.kind == UPLOAD_CLOUDLOG ? "cloudlog" : "eqsl");
        cJSON_AddNumberToObject(root, "uploaded", s_last_upload.uploaded);
        cJSON_AddNumberToObject(root, "failed",   s_last_upload.failed);
        cJSON_AddStringToObject(root, "error",    s_last_upload.error);
        if (s_last_upload.note[0])
            cJSON_AddStringToObject(root, "note", s_last_upload.note);
    }
    if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);

    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return err;
}

static const httpd_uri_t uri_upload_status = {
    .uri = "/api/upload_status", .method = HTTP_GET, .handler = upload_status_handler,
};

// GET /api/signal — just the S-meter peak dBm around the VFO, nothing else.
// Deliberately tiny so the web UI can poll it several times a second to make
// its S-meter track like the Tab5's (which samples at 5 Hz), instead of the
// GET /api/tone  - the TX audio tone, and the live occupancy of the 200-2800 Hz
//                  window that the Tab5's picker draws.
// POST /api/tone - {"hz":1650} and/or {"hold":true}
//
// The occupancy mask is the SAME one the automatic clear-slot picker uses
// (ft8_tx_get_tone_occupancy), not a second opinion assembled for display - so
// what the browser shows as busy is exactly what the device will refuse to
// transmit on.
//
// n_stations matters: a mask of all-clear with ZERO stations heard means
// "nothing decoded yet", not "the band is empty". The browser says so rather
// than painting a reassuring row of green.
/* GET /api/wf?since=N - the FT8 waterfall rows from row N on. The spectrum
 * WebSocket stays paused on the FT8 page; this is ~0.7 kB/s. Little-endian:
 * u32 first row number, u16 row count, u16 columns, then per row one flag byte
 * and the column levels. The buffer is in PSRAM, not on the httpd stack. */
static esp_err_t wf_get_handler(httpd_req_t *req)
{
    char query[32], val[16];
    uint32_t since = 0;
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "since", val, sizeof(val)) == ESP_OK)
        since = strtoul(val, NULL, 10);

    const uint32_t seq = ft8_wf_seq();
    const uint32_t oldest = ft8_wf_oldest();
    if (since < oldest || since > seq) since = oldest;

    const size_t row_len = 1 + FT8_WF_COLS;
    uint8_t *buf = heap_caps_malloc(8 + FT8_WF_ROWS * row_len, MALLOC_CAP_SPIRAM);
    if (!buf) return httpd_resp_send_500(req);
    uint16_t n = 0;
    for (uint32_t i = since; i < seq && n < FT8_WF_ROWS; i++) {
        uint8_t *row = buf + 8 + n * row_len;
        if (ft8_wf_row(i, row, row + 1)) n++;
        else since = i + 1;
    }
    const uint16_t cols = FT8_WF_COLS;
    memcpy(buf, &since, 4);
    memcpy(buf + 4, &n, 2);
    memcpy(buf + 6, &cols, 2);
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, (const char *)buf, 8 + n * row_len);
    free(buf);
    return err;
}

static esp_err_t tone_get_handler(httpd_req_t *req)
{
    int n_slots = 0, n_stations = 0;
    uint64_t mask_e = 0, mask_o = 0;
    ft8_tx_get_tone_occupancy_split(&mask_e, &mask_o, &n_slots, &n_stations);
    // The single-window view the verdict runs on, same rule as the device:
    // our window when knowable, the union otherwise.
    bool we = false;
    uint64_t mask = ft8_tx_get_parity_lock(&we) ? (we ? mask_e : mask_o)
                                                : (mask_e | mask_o);

    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);
    cJSON_AddNumberToObject(root, "hz",        ft8_tx_get_tone_pref_hz());
    cJSON_AddBoolToObject  (root, "hold",      ft8_tx_get_tone_hold());
    cJSON_AddNumberToObject(root, "min",       FT8_TX_TONE_MIN_HZ);
    cJSON_AddNumberToObject(root, "max",       FT8_TX_TONE_MAX_HZ);
    cJSON_AddNumberToObject(root, "step",      FT8_TX_TONE_STEP_HZ);
    cJSON_AddNumberToObject(root, "stations",  n_stations);
    // One char per 50 Hz slot: '1' busy, '0' free. A string, not a 64-bit number,
    // because JavaScript cannot hold 52 bits of integer without losing the low
    // ones to the double it would become.
    char bits[72];
    int n = n_slots > 0 && n_slots < (int)sizeof(bits) ? n_slots : 0;
    for (int i = 0; i < n; i++) bits[i] = (mask >> i) & 1ULL ? '1' : '0';
    bits[n] = '\0';
    cJSON_AddStringToObject(root, "busy", bits);
    // Both windows separately (Roy KI0ER): the browser draws an EVEN and an ODD
    // row, so the operator can choose window AND tone before arming anything.
    for (int i = 0; i < n; i++) bits[i] = (mask_e >> i) & 1ULL ? '1' : '0';
    cJSON_AddStringToObject(root, "busy_e", bits);
    for (int i = 0; i < n; i++) bits[i] = (mask_o >> i) & 1ULL ? '1' : '0';
    cJSON_AddStringToObject(root, "busy_o", bits);

    // The partner's tone, so the browser can mark it the way the Tab5 does -
    // you avoid it, but it is not "busy" in the same sense as a stranger.
    int partner = 0;
    if (ft8_qso_get_priority_freq(&partner) && partner > 0)
        cJSON_AddNumberToObject(root, "partner_hz", partner);

    // Whether a burst is currently mid-flight - NOT whether a change would be
    // refused. It won't be: ft8_qso_set_tx_tone_hz() queues the tone and
    // applies it the moment the burst ends (see its own comment - refusing
    // outright used to mean "whichever tone the burst started on" for the
    // rest of the QSO, since roughly 40% of attempts landed mid-burst). This
    // flag exists so the UI can say so, not so it can pretend to refuse.
    cJSON_AddBoolToObject(root, "busy_tx", ft8_tx_get_status(NULL, 0, NULL) == FT8_TX_ACTIVE);

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return err;
}

static esp_err_t tone_post_handler(httpd_req_t *req)
{
    char buf[128];
    int len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (len <= 0) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body"); return ESP_FAIL; }
    buf[len] = '\0';
    cJSON *root = cJSON_Parse(buf);
    if (!root) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json"); return ESP_FAIL; }

    cJSON *jhz = cJSON_GetObjectItem(root, "hz");
    cJSON *jhold = cJSON_GetObjectItem(root, "hold");

    // Same ORDER as the Tab5's Apply (ft8_tone_modal.c): move a running QSO
    // FIRST, because that is the only step that can be refused, and storing the
    // preference before a refusal would leave the two half-committed.
    if (cJSON_IsNumber(jhz)) {
        int hz = (int)jhz->valuedouble;
        if (hz < FT8_TX_TONE_MIN_HZ) hz = FT8_TX_TONE_MIN_HZ;
        if (hz > FT8_TX_TONE_MAX_HZ) hz = FT8_TX_TONE_MAX_HZ;
        if (ft8_qso_get_state() != FT8_QSO_IDLE) {
            char err[64] = {0};
            if (!ft8_qso_set_tx_tone_hz(hz, err, sizeof(err))) {
                cJSON_Delete(root);
                httpd_resp_set_type(req, "application/json");
                httpd_resp_set_status(req, "409 Conflict");
                char body[128];
                snprintf(body, sizeof(body), "{\"ok\":false,\"error\":\"%s\"}", err[0] ? err : "refused");
                return httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
            }
        }
        ft8_tx_set_tone_pref_hz(hz);
    }
    if (cJSON_IsBool(jhold)) ft8_tx_set_tone_hold(cJSON_IsTrue(jhold));

    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
}

// GET /api/memory  - all 32 memory channels.
// POST /api/memory - write one: {"idx":n,"freq_hz":..,"mode":"USB","label":".."}
//                    or clear one: {"idx":n,"clear":true}
//
// Recalling a channel deliberately needs no endpoint: the browser already has
// set_freq and set_mode, and recall IS those two things. Adding a "recall" action
// would put a second copy of that decision on the device for no gain.
static esp_err_t memory_get_handler(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);
    cJSON *arr = cJSON_AddArrayToObject(root, "slots");
    for (int i = 0; i < MEM_SLOTS; i++) {
        mem_slot_t s;
        if (!mem_channels_get(i, &s)) continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "idx", i);
        cJSON_AddBoolToObject  (o, "occupied", s.occupied != 0);
        if (s.occupied) {
            cJSON_AddNumberToObject(o, "freq_hz", (double)s.freq_hz);
            cJSON_AddStringToObject(o, "mode",  s.mode);
            cJSON_AddStringToObject(o, "label", s.label);
        }
        cJSON_AddItemToArray(arr, o);
    }
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return err;
}

static esp_err_t memory_post_handler(httpd_req_t *req)
{
    char buf[256];
    int len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (len <= 0) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body"); return ESP_FAIL; }
    buf[len] = '\0';
    cJSON *root = cJSON_Parse(buf);
    if (!root) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json"); return ESP_FAIL; }

    cJSON *ji = cJSON_GetObjectItem(root, "idx");
    if (!cJSON_IsNumber(ji) || ji->valuedouble < 0 || ji->valuedouble >= MEM_SLOTS) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "idx out of range");
        return ESP_FAIL;
    }
    int idx = (int)ji->valuedouble;

    if (cJSON_IsTrue(cJSON_GetObjectItem(root, "clear"))) {
        mem_channels_clear(idx);
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_send(req, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
    }

    // Start from what is already stored, so a partial edit (renaming a channel)
    // does not blank the fields it did not mention.
    mem_slot_t s;
    if (!mem_channels_get(idx, &s)) memset(&s, 0, sizeof(s));

    cJSON *jf = cJSON_GetObjectItem(root, "freq_hz");
    if (cJSON_IsNumber(jf)) s.freq_hz = (uint32_t)jf->valuedouble;
    const char *m = cJSON_GetStringValue(cJSON_GetObjectItem(root, "mode"));
    if (m) snprintf(s.mode, sizeof(s.mode), "%s", m);
    const char *l = cJSON_GetStringValue(cJSON_GetObjectItem(root, "label"));
    if (l) snprintf(s.label, sizeof(s.label), "%s", l);

    /* ⛔ T68: THE REASON THIS USED TO GIVE WAS FACTUALLY WRONG. It read "a
     * channel that cannot legally be tuned is worse than no channel" - but
     * RECEIVE IS UNRESTRICTED, and a memory is a receive target. Gyula HA3HZ
     * could not store an AM listening frequency on either surface.
     * Out-of-band TRANSMISSION is refused by T48's band guard at the key-down,
     * where the RF actually emitted is known. See mem_freq_picker_cb().
     *
     * A missing frequency is still a refusal: that is no channel at all, not
     * a receive-only one. */
    if (!s.freq_hz) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no frequency");
        return ESP_FAIL;
    }
    bool rx_only = !ui_validate_band_freq_hz(s.freq_hz, NULL, NULL);
    s.occupied = 1;
    mem_channels_set(idx, &s);
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    /* Tell the browser the same thing the Tab5 toasts, so neither surface
     * leaves it to be discovered at the moment of transmitting. */
    if (rx_only) {
        return httpd_resp_send(req,
            "{\"ok\":true,\"rx_only\":true,\"note\":\"outside the ham bands - "
            "stored for receive; transmitting there is refused\"}",
            HTTPD_RESP_USE_STRLEN);
    }
    return httpd_resp_send(req, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
}

// GET /api/settings - the settings a browser can usefully edit.
// POST /api/settings - apply a PARTIAL update; only the keys present are touched.
//
// Why a settings pair and not more per-setting actions: this is the drawer's
// content, and it grows. One endpoint that merges whatever it is given keeps the
// browser free to send a single field (a toggle) or a whole form, and keeps the
// device free of a dozen near-identical handlers.
//
// Deliberately NOT everything in the drawer. Callsign, grid, the CQ presets and
// the FT8 filter terms are here because they are TEXT, and typing them on glass
// is the worst part of setting the radio up. WiFi credentials are here too, so a
// second network can be added from a laptop - but the password is never sent
// BACK (see below). Left out on purpose: anything that is a live view control
// (zoom, pan, flat mode), which belongs to whichever screen you are looking at.
//
// Every setter below is the same one the drawer calls, so a value changed here is
// the value the Tab5 shows when its drawer is next opened.
static esp_err_t settings_get_handler(httpd_req_t *req)
{
    SETTINGS_ON_HEAP(c);
    settings_load_all(c);

    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);

    cJSON_AddStringToObject(root, "my_callsign", c->my_callsign);
    cJSON_AddStringToObject(root, "my_grid",     c->my_grid);
    cJSON_AddStringToObject(root, "my_state",    c->my_state);

    cJSON *cq = cJSON_AddObjectToObject(root, "cq");
    cJSON *msgs = cJSON_AddArrayToObject(cq, "msg");
    for (int i = 0; i < 3; i++) cJSON_AddItemToArray(msgs, cJSON_CreateString(c->cq_msg[i]));
    cJSON_AddNumberToObject(cq, "sel",        c->cq_sel);
    cJSON_AddNumberToObject(cq, "max_calls",  c->cq_max_calls);
    cJSON_AddNumberToObject(cq, "listen_every", c->cq_listen_every);

    cJSON *f = cJSON_AddObjectToObject(root, "filters");
    cJSON *fi = cJSON_AddArrayToObject(f, "incl");
    cJSON *fx = cJSON_AddArrayToObject(f, "excl");
    for (int i = 0; i < 2; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddBoolToObject(o, "en", c->ft8_filters.incl_en[i]);
        cJSON_AddStringToObject(o, "text", c->ft8_filters.incl_text[i]);
        cJSON_AddItemToArray(fi, o);
        cJSON *e = cJSON_CreateObject();
        cJSON_AddBoolToObject(e, "en", c->ft8_filters.excl_en[i]);
        cJSON_AddStringToObject(e, "text", c->ft8_filters.excl_text[i]);
        cJSON_AddItemToArray(fx, e);
    }
    cJSON_AddBoolToObject(f, "excl_worked_before", c->ft8_filters.excl_worked_before);
    cJSON_AddBoolToObject(f, "excl_plain_cq",      c->ft8_filters.excl_plain_cq);
    cJSON_AddBoolToObject(f, "incl_cq_only",       c->ft8_filters.incl_cq_only);
    cJSON_AddBoolToObject(f, "cq_show_others",     c->ft8_filters.cq_show_others);
    cJSON_AddBoolToObject(f, "hide_worked_before", c->ft8_filters.hide_worked_before);
    cJSON_AddBoolToObject(f, "robot_skip_directed_cq", c->ft8_filters.robot_skip_directed_cq);
    cJSON_AddBoolToObject(f, "tap_auto_work",      c->ft8_filters.tap_auto_work);
    cJSON_AddBoolToObject(f, "keep_calling_busy",  c->ft8_filters.keep_calling_busy);
    cJSON_AddBoolToObject(f, "skip_tx1",           c->ft8_filters.skip_tx1);
    cJSON_AddBoolToObject(f, "auto_pileup",        c->ft8_filters.auto_pileup);
    cJSON_AddBoolToObject(f, "cq_manual_pick",     c->ft8_filters.cq_manual_pick);
    cJSON_AddBoolToObject(f, "robot_en",           c->ft8_filters.robot_en);
    cJSON_AddNumberToObject(f, "robot_priority",   c->ft8_filters.robot_priority);
    cJSON_AddBoolToObject(f, "roster_only_wanted", c->ft8_filters.roster_only_wanted);
    cJSON_AddNumberToObject(f, "roster_wanted",    c->ft8_filters.roster_wanted);
    cJSON_AddNumberToObject(f, "roster_band_mode", c->ft8_filters.roster_band_mode);
    cJSON_AddBoolToObject(f, "roster_lotw_only",   c->ft8_filters.roster_lotw_only);
    cJSON_AddBoolToObject(f, "roster_new_calls",   c->ft8_filters.roster_new_calls);
    cJSON_AddBoolToObject(f, "roster_rr73_cq",     c->ft8_filters.roster_rr73_cq);
    cJSON_AddBoolToObject(f, "roster_wavelog",     c->ft8_filters.roster_wavelog);
    cJSON_AddNumberToObject(f, "roster_sub_groups", c->ft8_filters.roster_sub_groups);

    cJSON_AddBoolToObject(root, "spots_en",          c->spots_en);
    cJSON_AddBoolToObject(root, "rbn_en",            c->rbn_en);
    cJSON_AddBoolToObject(root, "spotmap_en",        c->spotmap_en);
    cJSON_AddBoolToObject(root, "cluster_en",        c->cluster_en);
    /* T27/T09: the settings POST has accepted these two since #221, but the
     * GET never returned them, so the web page had no value to show and no
     * control could be built. Audio source and its gain were Tab5-only for
     * that reason alone - the write path was already there. */
    cJSON_AddStringToObject(root, "rx_source",       rx_source_str(c->rx_source));
    cJSON_AddNumberToObject(root, "line_in_gain_db", c->line_in_gain_db);
    cJSON_AddBoolToObject(root, "sota_en",           c->sota_en);
    cJSON_AddBoolToObject(root, "wspr_en",           c->wspr_en);
    cJSON_AddBoolToObject(root, "wspr_net_en",       c->wspr_net_en);
    cJSON_AddBoolToObject(root, "ota_autodl",        c->ota_autodl);
    cJSON_AddBoolToObject(root, "spots_mode_filter", c->spots_mode_filter);
    // The last of the drawer's controls that had no remote equivalent. CW pitch and
    // the IF trim are per-unit calibration you set once and forget, which is
    // exactly the kind of thing you do not want to need the glass for; the charge
    // limit matters most when the Tab5 is somewhere you are not.
    cJSON_AddNumberToObject(root, "tune_snap_hz",   (double)settings_get_tune_snap_hz());
    cJSON_AddNumberToObject(root, "cw_pitch_hz",     (double)ui_get_cw_pitch_hz());
    /* CW keyer speed (Ralph Hellmig, 2026-10-10). Live from the radio, not a
     * stored setting - the QMX owns it and its front-panel encoder changes it
     * behind our back. -1 means it has not answered yet (the link may be
     * down), and is sent as -1 rather than as 0, because 0 is straight-key
     * mode and would read as a real speed. The GET also ASKS, so a page that
     * has just been opened shows the radio's current value instead of
     * whatever it was when the link came up. */
    cat_query_keyer_wpm();
    cJSON_AddNumberToObject(root, "keyer_wpm",       (double)cat_get_keyer_wpm());
    /* T139 CW monitor (Michael KZ4LY). Live from the radio for the same reason
     * as the keyer speed, and NOT persisted here: both values live in the
     * QMX's own EEPROM, and a copy on this side would be a second answer to
     * "what is the monitor level" - which is the half of his report that was
     * about not knowing who owned the value.
     *
     * cw_mon_max is the range the RADIO reported during MM discovery, and 0
     * means it never answered. The page must render 0 as "no control", never
     * as a 0-100 slider: the operation manual documents the default and no
     * range, so any scale invented on this side would be a fiction shown as
     * the radio's. cw_mon_vol is -1 and cw_mon_abs is -1 until it answers. */
    cat_query_sidetone();
    cJSON_AddNumberToObject(root, "cw_mon_vol",      (double)cat_get_sidetone_vol());
    cJSON_AddNumberToObject(root, "cw_mon_abs",      (double)cat_get_sidetone_absolute());
    cJSON_AddNumberToObject(root, "cw_mon_max",      (double)cat_sidetone_vol_max());
    /* CW PROFILES (#359, Uwe DL8UG). Four slots of {name, centre, filter mask}.
     * An empty slot is centre 0 and is sent as such, so the page renders it as
     * empty rather than inventing a default the operator never chose.
     *
     * The eight widths go WITH them, from cat_cw_filter_width() - the device
     * owns which widths exist and the page must not carry a second copy of that
     * list. Same rule that fixed the spot filter and the viewport today. */
    {
        /* The LIMITS come from the device too, for the same reason the widths
         * do. The page has to clamp a typed centre so the operator sees what
         * will really be stored, and a copy of 500/950/25 typed into the page
         * is a second source of truth that can drift from the radio's. */
        cJSON_AddNumberToObject(root, "cw_centre_min_hz",  (double)CW_CENTER_MIN_HZ);
        cJSON_AddNumberToObject(root, "cw_centre_max_hz",  (double)CW_CENTER_MAX_HZ);
        cJSON_AddNumberToObject(root, "cw_centre_step_hz", (double)CW_CENTER_STEP_HZ);
        cJSON_AddNumberToObject(root, "cw_profile_name_max", (double)CW_PROFILE_NAME_MAX);

        cJSON *w = cJSON_AddArrayToObject(root, "cw_filter_widths");
        for (int i = 0; w && i < CW_FILTER_COUNT; i++)
            cJSON_AddItemToArray(w, cJSON_CreateNumber((double)cat_cw_filter_width(i)));

        cJSON *arr = cJSON_AddArrayToObject(root, "cw_profiles");
        for (int i = 0; arr && i < CW_PROFILE_COUNT; i++) {
            char nm[12] = "";
            uint16_t centre = 0;
            uint8_t  mask = 0;
            settings_get_cw_profile(i, nm, sizeof(nm), &centre, &mask);
            cJSON *o = cJSON_CreateObject();
            if (!o) continue;
            cJSON_AddStringToObject(o, "name", nm);
            cJSON_AddNumberToObject(o, "centre_hz", (double)centre);
            cJSON_AddNumberToObject(o, "mask", (double)mask);
            cJSON_AddItemToArray(arr, o);
        }
    }
    cJSON_AddNumberToObject(root, "if_cal_hz",       (double)ui_get_if_cal_hz());
    cJSON_AddNumberToObject(root, "sb_lowcut_hz",   (double)settings_get_sb_lowcut_hz());
    cJSON_AddBoolToObject  (root, "charge_limit_en",  c->charge_limit_en);
    cJSON_AddNumberToObject(root, "charge_limit_pct", (double)c->charge_limit_pct);
    cJSON_AddBoolToObject(root, "psk_rx_en",         c->psk_rx_en);
    cJSON_AddBoolToObject(root, "bt_mouse_en",       c->bt_mouse_en);
    cJSON_AddNumberToObject(root, "swr_limit_x10",   c->swr_limit_x10);

    /* RX audio - the Tab5's Resource Management sliders, which had no web
     * equivalent at all until the parity sweep. Stored scaled exactly as
     * settings.h documents (gain /10, width x10, blend and overlap x100);
     * the browser shows the scaled number and the POST applies it live. */
    {
        cJSON *ra = cJSON_CreateObject();
        if (ra) {
            cJSON_AddNumberToObject(ra, "gain_d10",       settings_get_rxaud_gain_d10());
            cJSON_AddNumberToObject(ra, "pan_width_x10",  settings_get_rxaud_pan_width_x10());
            cJSON_AddNumberToObject(ra, "pan_blend_x100", settings_get_rxaud_pan_blend_x100());
            cJSON_AddNumberToObject(ra, "pan_ovlp_x100",  settings_get_rxaud_pan_ovlp_x100());
            cJSON_AddNumberToObject(ra, "agc_attack_ms",  settings_get_rxaud_agc_attack_ms());
            /* The AM filter the Tab5 demodulates through, as the RF width the
             * operator sees - NOT the radio's fixed 3.2 kHz, which is in its
             * own audio and not in the I/Q path. */
            cJSON_AddNumberToObject(ra, "am_bw_hz",
                                    settings_get_rxaud_am_half_bw_h100() * 200);
            cJSON_AddNumberToObject(ra, "agc_release_ms", settings_get_rxaud_agc_release_ms());
            cJSON_AddBoolToObject  (ra, "agc_off",        settings_get_rxaud_agc_off());
            /* ⛔ THE ENABLE AND THE VOLUME WERE TAB5-ONLY until 2026-10-17.
               Every knob around them was reachable - gain, pan, AGC, AM
               bandwidth - but not the switch that decides whether any of it
               runs, nor the volume. Found by ticking the box and still
               reading frame_count=0 with no way to set it back from here.
               ⛔ "en" IS THE STORED FLAG, and the comment here used to claim
               it was the live path. It is not: rx_audio_is_enabled() returns
               s_enabled, so a POST of {"rxaudio":{"en":true}} reads back
               en:true while the codec is still closed and frame_count stays 0
               (measured 2026-10-22, T66). The codec is opened at boot or not
               at all - see rx_audio_restart_pending() in rx_audio.h - and the
               Tab5 toasts that restart while the browser had no way to see
               it. So the stored flag keeps its name and the pending restart
               gets its own field. */
            cJSON_AddBoolToObject  (ra, "en",              rx_audio_is_enabled());
            cJSON_AddBoolToObject  (ra, "restart_pending", rx_audio_restart_pending());
            cJSON_AddNumberToObject(ra, "vol",            rx_audio_get_volume());
            cJSON_AddNumberToObject(ra, "cw_peak_hz",     rx_audio_get_cw_peak_hz());
            cJSON_AddBoolToObject  (ra, "hp_mute_en",     settings_get_hp_mute_en());
            cJSON_AddItemToObject(root, "rxaudio", ra);
        }
    }
    cJSON_AddBoolToObject(root, "pskreporter_en",    c->pskreporter_en);
    cJSON_AddBoolToObject(root, "greylist_en",       c->greylist_en);
    cJSON_AddBoolToObject(root, "tx_band_guard_off", c->tx_band_guard_off);
    cJSON_AddBoolToObject(root, "tx_subnet_interlock", c->tx_subnet_interlock);
    // #221 API AUDIT, read side: these were WRITE-ONLY - settable but not
    // readable, so a script could change them and never confirm what it had
    // done, and could not restore what it found. An API that only writes is
    // half an API.
    cJSON_AddBoolToObject(root,   "flat_mode",        c->flat_mode);
    cJSON_AddBoolToObject(root,   "ft8_early_decode", c->ft8_early_decode);
    cJSON_AddBoolToObject(root,   "resmon_en",        c->resmon_en);
    cJSON_AddBoolToObject(root,   "tx_tone_hold",     c->tx_tone_hold);
    cJSON_AddNumberToObject(root, "tx_tone_hz",       (double)c->tx_tone_hz);
    cJSON_AddNumberToObject(root, "cw_cal_hz",        (double)c->cw_cal_hz);
    // The FT8/FT4 sub-mode and its frequency are read-only here on purpose -
    // they are CHANGED through the "set_ft8_mode" action, which also retunes the
    // radio and clears the decode list. Reporting them lets a caller check the
    // result of that action, which it previously could not do at all.
    cJSON_AddStringToObject(root, "ft8_op_mode",
                            c->ft8_op_mode == 1 ? "ft4" : "ft8");
    cJSON_AddNumberToObject(root, "ft8_freq_hz",      (double)c->ft8_freq_hz);
    cJSON_AddNumberToObject(root, "ft4_freq_hz",      (double)c->ft4_freq_hz);   // T89
    cJSON_AddNumberToObject(root, "js8_freq_hz",      (double)c->js8_freq_hz);   // T89
    cJSON_AddNumberToObject(root, "hound_mode",      c->hound_mode);
    cJSON_AddBoolToObject(root, "sim_mode_en",       c->sim_mode_en);
    cJSON_AddNumberToObject(root, "wspr_dial_hz",  c->wspr_dial_hz);
    /* PORT.A: drive only the selected relay pin, leaving the other hi-Z.
     * A preference about the station's wiring, so it lives here and not in
     * the gpio_pulse action, whose pin/level/ms describe ONE pulse. */
    cJSON_AddBoolToObject(root, "relay_solo_pin", c->gpio_relay_solo);
    cJSON_AddBoolToObject(root,   "wspr_tx_en",    c->wspr_tx_en);
    cJSON_AddBoolToObject(root,   "wspr_pa_reduce", c->wspr_pa_reduce);
    /* Tenths of a volt, 0 when nothing is outstanding. Exposed so "is the
     * radio currently turned down, and to what does it owe a restore?" is
     * answerable without a serial log - the same reasoning as wspr_dump_cycles. */
    cJSON_AddNumberToObject(root, "wspr_pa_saved_x10", c->wspr_pa_saved_x10);
    /* Cycles still to be dumped. Exposed because otherwise "is a dump armed?"
     * is only answerable from the serial log - and the arm reply tells you what
     * happened at the time, not what the state is now. A persisted request that
     * cannot be read back is the same silent-state trap as the rest of this
     * file's warnings. */
    cJSON_AddNumberToObject(root, "wspr_dump_cycles", c->wspr_dump_cycles);
    cJSON_AddNumberToObject(root, "wspr_tx_cycles", c->wspr_tx_cycles);
    cJSON_AddNumberToObject(root, "wspr_rx_cycles", c->wspr_rx_cycles ? c->wspr_rx_cycles : 4);
    /* Added 2026-09-18: settable on the Tab5's drawer only, and it is not a
       cosmetic flag - claiming GPS stops the Tab5 maintaining the radio's
       clock, so a wrong answer costs FT8 timing. See #173. */
    cJSON_AddBoolToObject(root, "qmx_gps", c->qmx_gps);
    cJSON_AddNumberToObject(root, "wspr_tx_dbm",   c->wspr_tx_dbm);
    /* ⛔ BAND NAMES, NEVER THE MASK. wspr_hop_mask is a bitmask over kBands'
     * own index order, so publishing the number would ask the operator to know
     * an internal encoding - the exact thing the swr_limit_x10 row was rewritten
     * to stop doing. The device owns the table, so it does the conversion and
     * the browser only ever sees "40,30,20".
     *
     * ⚠ There is deliberately NO separate wspr_hop_en here. The Tab5 derives it
     * (hopping is on exactly when more than one band is ticked), and a second
     * switch would be a second thing to get wrong - see hop_toggled_cb(). */
    {
        int nb = 0;
        const wspr_band_t *bl = wspr_bands(&nb);
        char hops[96]; int hn = 0; hops[0] = 0;
        for (int i = 0; i < nb && i < 16; i++) {
            if (!(c->wspr_hop_mask & (1u << i))) continue;
            hn += snprintf(hops + hn, sizeof(hops) - hn, "%s%s",
                           hn ? "," : "", bl[i].name);
            if (hn >= (int)sizeof(hops)) break;
        }
        cJSON_AddStringToObject(root, "wspr_hop_bands", hops);
    }
    /* FT8/FT4 band hopping: band names, same rule as wspr_hop_bands above.
     * Not sent while FT8_HOP_ENABLED is 0 (settings.h): the page hides a row
     * whose value is absent, so the three hop rows disappear with it. */
    if (FT8_HOP_ENABLED) {
        char hops[64]; int hn = 0; hops[0] = 0;
        for (int i = 0; i < ft8_hop_band_count(); i++) {
            if (!(c->ft8_hop_mask & (1u << i))) continue;
            hn += snprintf(hops + hn, sizeof(hops) - hn, "%s%s", hn ? "," : "",
                           ft8_hop_band_name(i));
            if (hn >= (int)sizeof(hops)) break;
        }
        cJSON_AddStringToObject(root, "ft8_hop_bands", hops);
    }
    /* Operator 2026-11-26: the stay per band and the TXCQ period sit with the
     * hop bands. Unknown stay values read as 2, as ft8_hop.c does. */
    if (FT8_HOP_ENABLED)
        cJSON_AddNumberToObject(root, "ft8_hop_minutes",
            ft8_hop_dwell_valid(c->ft8_hop_dwell_min) ? c->ft8_hop_dwell_min : 2);
    cJSON_AddNumberToObject(root, "ft8_cq_period", c->ft8_cq_parity);
    if (FT8_HOP_ENABLED)
        cJSON_AddBoolToObject(root, "ft8_hop_cq_split", c->ft8_hop_cq_split);
    cJSON_AddNumberToObject(root, "wspr_hop_minutes", 2 * (c->wspr_hop_stay_cycles ? c->wspr_hop_stay_cycles : 1));
    // ARRL Field Day (#210, Randy N4OPI wanted the Filter modal reachable from the
    // browser). Everything else in that modal was already here; this was the gap.
    cJSON_AddBoolToObject(root,   "field_day_en", c->field_day_en);
    cJSON_AddStringToObject(root, "fd_class",     c->fd_class);
    cJSON_AddStringToObject(root, "fd_section",   c->fd_section);
    cJSON_AddBoolToObject(root, "cw_decode_en", c->cw_decode_en);
    /* T113. No Today/All filter exists in the browser's log view, so this is
     * read/write for config export and restore rather than for a web control -
     * the alternative is a stored preference the API cannot see, which is
     * exactly the Tab5-only class T27 is a sweep for. */
    cJSON_AddBoolToObject(root, "log_view_all", c->log_view_all);
    cJSON_AddNumberToObject(root, "cw_decode_rows", (double)c->cw_decode_rows);
    cJSON_AddBoolToObject(root, "distance_in_miles", c->distance_in_miles);
    cJSON_AddNumberToObject(root, "freq_sep_style", (double)c->freq_sep_style);
    cJSON_AddBoolToObject(root, "rit_pill_show",     c->rit_pill_show);
    cJSON_AddBoolToObject(root, "still_view",        c->still_view);
    cJSON_AddNumberToObject(root, "spur_mode",       c->spur_mode);
    cJSON_AddBoolToObject(root, "iq_enabled",        c->iq_enabled);
    cJSON_AddNumberToObject(root, "qmx_vol_db",      c->qmx_vol_db);
    // -1 until the radio has answered RG;. The browser must show that as
    // "unknown" rather than as 0 dB, which is a real and very deaf setting.
    cJSON_AddNumberToObject(root, "cw_tx_offset_hz", c->cw_tx_offset_hz);
    cJSON_AddNumberToObject(root, "cw_send_wpm", c->cw_send_wpm);
    cJSON_AddNumberToObject(root, "qmx_rf_gain_db",  cat_get_rf_gain());
    /* Refresh for the next GET, as the drawer does on open - but at most once
     * every 30 s. RF gain is per band and changes only when someone changes it,
     * and a page polling this endpoint was sending an RG; (3 log lines) every
     * few seconds (log audit 2026-09-13). */
    {
        static int64_t s_last_rg_us;
        int64_t now = esp_timer_get_time();
        if (cat_get_rf_gain() < 0 || now - s_last_rg_us > 30000000) {
            s_last_rg_us = now;
            cat_query_rf_gain();
        }
    }
    cJSON_AddNumberToObject(root, "bandplan_region", c->bandplan_region);

    // Display & waterfall - the "tune it from the laptop while watching the
    // Tab5" group. Flip-180 is deliberately absent: you set that standing at
    // the device, because it depends on how it is physically mounted.
    cJSON *d = cJSON_AddObjectToObject(root, "display");
    cJSON_AddNumberToObject(d, "wf_black_db",    c->wf_black_db);
    cJSON_AddNumberToObject(d, "wf_contrast_db", c->wf_contrast_db);
    cJSON_AddNumberToObject(d, "wf_floor_blend", c->wf_floor_blend);
    cJSON_AddNumberToObject(d, "wf_window",      c->wf_window);
    /* Added 2026-09-18: it was a Tab5-drawer setting only, while every other
       waterfall control on the same drawer row was already here. */
    cJSON_AddNumberToObject(d, "wf_rows_per_s",  c->wf_rows_per_s);
    cJSON_AddNumberToObject(d, "peak_hold_s",    c->spec_peak_s);
    cJSON_AddNumberToObject(d, "colormap",       c->colormap_idx);
    cJSON_AddNumberToObject(d, "brightness",     c->brightness_pct);
    cJSON_AddNumberToObject(d, "sleep_min",      c->display_sleep_min);
    cJSON_AddNumberToObject(d, "db_min",         c->db_min);
    cJSON_AddNumberToObject(d, "db_max",         c->db_max);
    /* TWO NAMES FOR ONE STORED VALUE, and the difference is the point.
     * `ema_pct` is the EMA COEFFICIENT x 100 - what it has always been, so
     * every config file and script written before 2026-10-24 still means what
     * it meant. `smooth_pct` is the same number inverted, which is what an
     * operator means by smoothing: higher is smoother. The settings form shows
     * smooth_pct; the raw one stays accepted and reported. See the block above
     * smoothing_label() in ui.c for why the surface was inverted. */
    cJSON_AddNumberToObject(d, "ema_pct",        (int)(c->ema_alpha * 100.0f + 0.5f));
    cJSON_AddNumberToObject(d, "smooth_pct", 100 - (int)(c->ema_alpha * 100.0f + 0.5f));
    cJSON_AddBoolToObject  (d, "flip",           c->display_flip);

    // SSID yes, password never: it would put the operator's WiFi key in every
    // browser cache and proxy log that ever touched this page. The form sends a
    // password only when the operator types a new one.
    cJSON_AddStringToObject(root, "wifi_ssid", c->wifi_ssid);
    cJSON_AddBoolToObject(root, "wifi_pass_set", c->wifi_pass[0] != '\0');
    // Preferred network for wifi.c's roam-on-failure fallback (Randy N4OPI,
    // 2026-09-23: a DMZ network and a home LAN both remembered, and no way to
    // say which should win a reboot when both are reachable). Not secret, so
    // returned like wifi_ip - the operator needs to see what is set in order
    // to change or clear it.
    {
        char pref[33];
        settings_get_wifi_preferred_ssid(pref);
        cJSON_AddStringToObject(root, "wifi_prefer_ssid", pref);
    }
    /* The remembered SSIDs, so the operator can SEE what is valid to type into
     * the two fields above.
     *
     * Randy N4OPI, 2026-09-24. Both "Network name" and "Preferred network"
     * require a network the Tab5 already knows - the second one says so in its
     * help text - and until now nothing anywhere showed that list. The
     * operator had to remember which networks a Tab5 had ever connected to,
     * and a typo produced silence. Names only, never the passwords: the same
     * rule as wifi_ssid above, and an SSID is broadcast in clear anyway. */
    {
        static EXT_RAM_BSS_ATTR wifi_known_t kn[WIFI_KNOWN_MAX];
        int n = settings_wifi_known_get(kn, WIFI_KNOWN_MAX);
        cJSON *arr = cJSON_AddArrayToObject(root, "wifi_known");
        for (int i = 0; arr && i < n; i++)
            cJSON_AddItemToArray(arr, cJSON_CreateString(kn[i].ssid));
    }
    // Static IP. Unlike the password these ARE returned: they are not secret,
    // and an operator who set a fixed address needs to see what it is in order
    // to change it.
    cJSON_AddStringToObject(root, "wifi_ip",   c->wifi_ip);
    cJSON_AddStringToObject(root, "wifi_mask", c->wifi_mask);
    cJSON_AddStringToObject(root, "wifi_gw",   c->wifi_gw);
    cJSON_AddStringToObject(root, "wifi_dns",  c->wifi_dns);

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return err;
}

// Current stored dB range, for a partial db_min/db_max update: the half not
// supplied keeps its stored value rather than an invented default.
static float c_cur_db_min(void) { qmx_settings_t c; settings_load_all(&c); return c.db_min; }
static float c_cur_db_max(void) { qmx_settings_t c; settings_load_all(&c); return c.db_max; }

static esp_err_t settings_post_handler(httpd_req_t *req)
{
    // ⚠ READ THE WHOLE BODY. This was a fixed char buf[1024] and a SINGLE
    // httpd_req_recv() with no loop, so it worked only for as long as the settings
    // form stayed under 1 KB and every byte happened to arrive in one read. Adding
    // one checkbox took the form past 1024 bytes: the body arrived truncated, the
    // JSON failed to parse, and the browser got "Save failed (HTTP 400)" with no clue
    // why. The form only ever grows, so size it from content_len and loop - the same
    // discipline /api/config already uses.
    //
    // Buffer comes from PSRAM: this is several KB on the httpd task's stack
    // otherwise, and a >16 KB plain malloc would land in scarce internal RAM
    // (CLAUDE.md, SPIRAM_MALLOC_ALWAYSINTERNAL).
    int total = req->content_len;
    if (total <= 0)      { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body"); return ESP_FAIL; }
    if (total > 65536)   { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body too large"); return ESP_FAIL; }

    char *buf = heap_caps_malloc((size_t)total + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) { httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "oom"); return ESP_FAIL; }

    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, buf + got, (size_t)(total - got));
        if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;      // retry, do not give up
        if (r <= 0) { free(buf); httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "short body"); return ESP_FAIL; }
        got += r;
    }
    buf[got] = '\0';

    cJSON *root = cJSON_Parse(buf);
    free(buf);            // cJSON_Parse copies what it keeps, so this is safe here
    if (!root) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json"); return ESP_FAIL; }

    // MERGE, never replace: a browser sending one toggle must not reset the rest
    // to whatever its (possibly stale) form last read. Same principle as the
    // config-file import.
    const char *s;
    cJSON *it;

    /* ⛔ WHAT COULD NOT BE DONE IS A WARNING, NOT A FAILED SAVE.
     *
     * Randy N4OPI, 2026-10-19: "I am now unable to save settings in the
     * Settings page on the WebUI unless there is a QMX connected... Instead of
     * 'Saving..Saved' it reports 'Save Failed (HTTP 400)'." His log names the
     * field four times:
     *
     *     W (132998) httpd_txrx: httpd_resp_send_err: 400 Bad Request -
     *                            keyer speed: no CAT link to the radio
     *
     * The page posts EVERY field it has rendered on every Save, touched or
     * not, so an unreachable radio made the keyer-speed pass-through fail a
     * save of the callsign. And the line after each 400 in his log is
     * `settings: flushed` - so part of the save had already landed while the
     * page said it had failed, which is the worse half of the defect.
     *
     * The rule this now follows: a 400 means NOTHING was stored, so every
     * refusal that is a property of the PAYLOAD is checked here, before a
     * single setting is applied. Anything the device simply cannot deliver
     * right now - the radio is not plugged in - is applied as far as it goes
     * and reported in `warnings`, with the save succeeding. */
    char warn[3][112];
    int  n_warn = 0;
    #define SET_WARN(...) do { \
        if (n_warn < (int)(sizeof(warn) / sizeof(warn[0]))) \
            snprintf(warn[n_warn++], sizeof(warn[0]), __VA_ARGS__); \
    } while (0)

    /* Payload validation, before anything is applied. An unknown rx_source is
     * a malformed request and nothing about the rest of the body should be
     * stored because of it. This check USED to sit at the apply site further
     * down, where it rejected after the callsign had already been written. */
    if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(root, "rx_source")))) {
        if (strcasecmp(s, rx_source_str(rx_source_parse(s))) != 0) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                "rx_source: unknown or not implemented in this build "
                "(qmx_usb and line_in are the working sources)");
            return ESP_FAIL;
        }
    }

    /* PORT.A mode. This is the sequencer, not a plain store: it hands the pins
     * between the relay and the Unit GPS UART, and it can REFUSE (a pulse in
     * flight, or the UART failing to start). A refusal is a 400 carrying the
     * reason, because the page has already drawn what the operator asked for
     * and only a real answer tells it to go back.
     *
     * ⚠ FIRST, ahead of the callsign and grid it used to follow. It is the one
     * remaining refusal that can only be discovered by attempting it, so it has
     * to be attempted before anything else is written - otherwise its 400 still
     * means "some of your save landed". */
    if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(root, "port_a_mode")))) {
        if (!settings_set_port_a_mode(port_a_mode_parse(s))) {
            cJSON_Delete(root);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                "PORT.A mode not changed: a relay pulse or power cycle is running, or the Unit GPS UART failed to start");
            return ESP_FAIL;
        }
    }

    if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(root, "my_callsign")))) settings_set_my_callsign(s);
    if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(root, "my_grid"))))     settings_set_my_grid(s);
    if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(root, "my_state"))))    settings_set_my_state(s);

    /* RX input source. Unlike port_a_mode this switches NOTHING live: the
     * source is latched at boot (rx_source_t), so the store always succeeds
     * and the only honest answer is to say a restart is needed. The reply
     * carries "restart_required" so a page cannot show the new source as if
     * the board were already listening to it.
     *
     * A source this build does not implement is REFUSED with a 400 rather
     * than silently coerced to the radio: over HTTP there is no dropdown to
     * snap back, so a quiet substitution would leave a script believing it
     * had selected the jack. */
    {
        /* CW keyer speed -> the radio, over CAT. Not persisted: the QMX owns
         * it, and storing a copy here would fight the radio's own encoder.
         * 0 is passed through, because 0 is straight-key mode (op manual
         * 4.5) and clamping it away would remove the one setting that is
         * genuinely useful for a tune-up. */
        cJSON *it = cJSON_GetObjectItem(root, "keyer_wpm");
        if (cJSON_IsNumber(it)) {
            int wpm = it->valueint;
            if (wpm < 0)   wpm = 0;
            if (wpm > 999) wpm = 999;   /* the 3-digit CAT field, nothing more */
            /* ⛔ A WARNING, NOT A 400 - Randy N4OPI's report. The radio not
             * being plugged in says nothing about the rest of the save, and
             * this field is not even stored here: the QMX owns it, so there
             * is nothing to keep for later and nothing else depends on it.
             * Failing the request made every other setting on the page
             * unsavable without a radio. */
            if (!cat_is_ready())
                SET_WARN("CW keyer speed was not sent - no CAT link to the radio");
            else
                cat_request_keyer_wpm((uint16_t)wpm);
        }
    }

    {
        /* T139 CW monitor -> the radio, over CAT, never stored here.
         *
         * Both halves accepted in one POST and drained together, which is also
         * how the Tab5 sends them: an MM write needs MU; to take effect and
         * MU; drops IQ mode, so two separate writes would flatten the spectrum
         * twice for one change of mind.
         *
         * ⛔ A WARNING, NOT A 400, for the same reason as the keyer speed
         * above (Randy N4OPI): no CAT link says nothing about the rest of the
         * save, and there is nothing stored on this side to keep for later.
         *
         * An out-of-range level is clamped by cat_request_sidetone_vol()
         * against the range the RADIO reported, not against one named here. */
        cJSON *itv = cJSON_GetObjectItem(root, "cw_mon_vol");
        cJSON *ita = cJSON_GetObjectItem(root, "cw_mon_abs");
        bool want_v = cJSON_IsNumber(itv) && itv->valueint >= 0;
        bool want_a = cJSON_IsNumber(ita) && ita->valueint >= 0;
        if (want_v || want_a) {
            if (!cat_is_ready()) {
                SET_WARN("CW monitor was not sent - no CAT link to the radio");
            } else if (want_v && cat_sidetone_vol_max() == 0) {
                SET_WARN("CW monitor level was not sent - this radio has not "
                         "reported the setting over CAT");
                if (want_a) cat_request_sidetone_absolute(ita->valueint != 0);
            } else {
                if (want_a) cat_request_sidetone_absolute(ita->valueint != 0);
                if (want_v) cat_request_sidetone_vol((uint16_t)itv->valueint);
            }
        }
    }

    /* The unknown-value refusal for this field is NOT here any more - it is in
     * the validation pre-pass at the top, where a 400 still means nothing was
     * stored. Deleted rather than left behind: a duplicate that only
     * misbehaves in a third case outlives everyone's memory of why. */
    if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(root, "rx_source")))) {
        uint8_t want = rx_source_parse(s);
        if (settings_set_rx_source(want))
            ESP_LOGW(TAG, "rx_source -> %s over HTTP (restart required)",
                     rx_source_str(want));
    }
    {
        cJSON *it = cJSON_GetObjectItem(root, "line_in_gain_db");
        if (cJSON_IsNumber(it)) {
            uint8_t db = line_in_gain_db_normalize((uint8_t)it->valueint);
            settings_set_line_in_gain_db(db);
            /* Live on a running codec, so unlike the source this one really
             * has taken effect by the time the reply is sent. */
            if (line_in_running()) line_in_set_gain_db(db);
        }
    }

    // #221 API AUDIT: the settings below had NO route at all - not here, not via
    // a dedicated endpoint - so anything driving the device over HTTP (a script,
    // a test, another program) could not reach them even though the drawer can.
    // Same MERGE rule as everything else: only keys actually present are applied.
    //
    // Deliberately NOT added: ft8_op_mode and ft8_freq_hz. Switching sub-mode
    // also retunes the radio and clears the decode list, so it has its own
    // action ("set_ft8_mode") that defers to the LVGL task rather than writing
    // a setting behind the UI's back.
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "flat_mode"))) {
        /* Store AND apply. Storing alone left the live spectrum on whatever it
           was until the next boot, so the setting agreed with nothing. */
        settings_set_flat_mode(cJSON_IsTrue(it));
        ui_request_flat_mode(cJSON_IsTrue(it));
    }
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "cw_decode_en")))
        settings_set_cw_decode_en(cJSON_IsTrue(it));
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "log_view_all")))
        settings_set_log_view_all(cJSON_IsTrue(it));
    /* 2 or 4 only; the setter refuses anything else rather than storing it,
       so a bad value cannot produce a pane nobody has seen. */
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "cw_decode_rows")))
        settings_set_cw_decode_rows((uint8_t)it->valueint);
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "distance_in_miles")))
        settings_set_distance_in_miles(cJSON_IsTrue(it));
    /* #302: 0 = 14.074.000, 1 = 14,074,000. Anything else is refused by the
       setter rather than stored, so a bad value cannot produce a readout
       nobody has seen. */
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "freq_sep_style")))
        settings_set_freq_sep_style((uint8_t)it->valueint);
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "greylist_en")))
        settings_set_greylist_en(cJSON_IsTrue(it));
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "ft8_early_decode")))
        settings_set_ft8_early_decode(cJSON_IsTrue(it));
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "field_day_en")))
        settings_set_field_day_en(cJSON_IsTrue(it));
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "spots_en")))
        settings_set_spots_en(cJSON_IsTrue(it));
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "sota_en")))
        settings_set_sota_en(cJSON_IsTrue(it));
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "ota_autodl")))
        settings_set_ota_autodl(cJSON_IsTrue(it));
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "rbn_en")))
        settings_set_rbn_en(cJSON_IsTrue(it));
    // spotmap_en POST handling REMOVED 2026-09-13 - there is no SelfSpotter
    // view on the web, so this was a switch a web-only user could turn on for
    // a screen they could never see the result of. spot_map_view.c's own
    // show()/hide() is the sole authority now (settings.h).
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "pskreporter_en")))
        settings_set_pskreporter_en(cJSON_IsTrue(it));
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "resmon_en")))
        settings_set_resmon_en(cJSON_IsTrue(it));
    /* ⛔ THE SAME HALF-WIRING AS tx_tone_hz BELOW - and it sat three lines
     * away from that fix for ten days.
     *
     * This wrote NVS, answered {"ok":true}, and ft8_tx_pick_tone_hz() went on
     * reading the module's own s_tone_hold, which nobody had told. Measured on
     * the bench 2026-10-04: hold was set false over /api/settings, the call
     * returned ok, and the very next CQ still logged "TX tone held at 300 Hz -
     * no clear-slot scan" - onto a tone the firmware had ITSELF just reported
     * as 52/52 slots busy from 10 stations. The operator sees Saved, sees no
     * change, and has no way to tell the setting never arrived.
     *
     * ⭐ The 2026-09-24 fix below carried a comment naming this exact defect
     * class and fixed only the key that had been reported. Fixing the instance
     * and not the class cost a second bench session. ft8_tx_set_tone_hold()
     * persists it too, so the settings_set_ call is no longer needed here. */
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "tx_tone_hold")))
        ft8_tx_set_tone_hold(cJSON_IsTrue(it));
    /* ⛔ THE STORED TONE AND THE LIVE TONE ARE TWO DIFFERENT THINGS.
     *
     * Found on the bench 2026-09-24 while setting up an FT8 test: this wrote
     * NVS, answered {"ok":true}, and the radio went on transmitting on the old
     * tone - because ft8_tx_get_tone_pref_hz(), which every transmission
     * actually reads, was never told. The operator sees "Saved" and no change,
     * which is the same defect class as the WiFi preferred network in the same
     * session: a setter that persists a value without applying it.
     *
     * /api/tone has always done this correctly (tone_post_handler), so the
     * Tab5's own tone picker and the web tone control were fine - it was only
     * this generic settings key that was half-wired.
     *
     * ft8_qso_set_tx_tone_hz() is the right call when a QSO is live: it QUEUES
     * the tone so a burst already on air is never retuned mid-message. When
     * idle there is nothing to queue behind, so the preference is set
     * directly. Same order as tone_post_handler and the Tab5's Apply. */
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "tx_tone_hz"))) {
        int hz = (int)it->valuedouble;
        if (hz < FT8_TX_TONE_MIN_HZ) hz = FT8_TX_TONE_MIN_HZ;
        if (hz > FT8_TX_TONE_MAX_HZ) hz = FT8_TX_TONE_MAX_HZ;
        if (ft8_qso_get_state() != FT8_QSO_IDLE) {
            char terr[64] = { 0 };
            if (!ft8_qso_set_tx_tone_hz(hz, terr, sizeof terr))
                ESP_LOGW(TAG, "web: tone %d Hz refused: %s", hz, terr);
        } else {
            ft8_tx_set_tone_pref_hz(hz);
        }
        settings_set_tx_tone_hz((uint16_t)hz);
    }
    /* Same class as tx_tone_hold above, swept 2026-10-04. Both of these are
     * READ from a ui.c static (s_cw_pitch_hz via ui_get_cw_pitch_hz(),
     * s_cw_cal_hz at the touch-tune sum), so persisting alone changed nothing
     * until the next boot. ui_set_* persists too, so this is not a double
     * write.
     * ⚠ ui_set_cw_pitch_hz() also sends MMCW to the radio. That is the point -
     * it is exactly what the Tab5's own control does, and "applied" has to mean
     * the same thing on both surfaces. Neither function touches LVGL, so both
     * are safe on this HTTP task. */
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "cw_pitch_hz")))
        ui_set_cw_pitch_hz((uint16_t)it->valuedouble);
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "cw_cal_hz")))
        ui_set_cw_cal_hz((int16_t)it->valuedouble);
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "tune_snap_hz")))
        settings_set_tune_snap_hz((uint16_t)it->valuedouble);   /* #347 - the setter clamps to the offered values */

    /* CW profiles, same array shape they are served in. ABSENT means "not
     * edited" - a page from an older firmware posts every field it knows, and
     * must not silently clear four slots it never showed. Present-but-empty
     * (centre 0) is a deliberate clear and is honoured. */
    {
        cJSON *arr = cJSON_GetObjectItem(root, "cw_profiles");
        if (cJSON_IsArray(arr)) {
            int n = cJSON_GetArraySize(arr);
            if (n > CW_PROFILE_COUNT) n = CW_PROFILE_COUNT;
            for (int i = 0; i < n; i++) {
                cJSON *o = cJSON_GetArrayItem(arr, i);
                if (!cJSON_IsObject(o)) continue;
                const char *nm = cJSON_GetStringValue(cJSON_GetObjectItem(o, "name"));
                cJSON *c = cJSON_GetObjectItem(o, "centre_hz");
                cJSON *m = cJSON_GetObjectItem(o, "mask");
                settings_set_cw_profile(i, nm ? nm : "",
                                        cJSON_IsNumber(c) ? (uint16_t)c->valuedouble : 0,
                                        cJSON_IsNumber(m) ? (uint8_t)m->valuedouble : 0);
            }
        }
    }

    // ⛔ sim_mode_en is exposed on purpose and is the one to be careful with: it
    // is what lets a test drive full QSOs with NO radio attached, and ft8_tx.c
    // hard-refuses to key the QMX while it is set. Turning it ON is safe;
    // leaving it on is what produces phantom contacts in a real log.
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "sim_mode_en")))
        settings_set_sim_mode_en(cJSON_IsTrue(it));
    /* WSPR. wspr_tx_en is the one that can put a signal on the air, so it gets
     * the same deliberate treatment as sim_mode_en above. wspr_tx_dbm is a
     * DECLARED power published with every spot - a wrong value here is
     * misinformation about the operator's station, not a display bug. */
    /* ⛔ AND RETUNE THE RADIO, which this did not do for as long as it existed.
     *
     * John W5JSS, 2026-10-18: "I tried changing the band in the WSPR drawer,
     * but the QMX didn't update unless I turned on TX." He was driving from the
     * browser, and this handler wrote the stored dial and stopped there. The
     * Tab5's own band picker (wspr_screen_view.c's bp_apply) does four things:
     * stores the dial, resets the waterfall floor for the new band, writes the
     * frequency with cat_set_frequency_forced(), and moves the top bar. Three
     * of them were missing here, so the page said 20 m while the radio stayed
     * on 15 m - and his log says so outright:
     *
     *   W (29504045) wspr_view: dial MISMATCH: the radio is tuned to
     *       21.094600 MHz but this page is set to 14.095600 MHz
     *
     * which also means the spots he did hear would have been reported to
     * wsprnet on the wrong frequency. The page's own dial push is a bounded
     * one-shot armed by entering the page, so nothing else was going to
     * correct it.
     *
     * ⚠ The same class the comment two blocks down is pleased about catching
     * ("that is precisely the swr_limit_x10 bug the v1.6.0 parity pass found").
     * A POST case existed here, so the diff of the two surfaces showed a match;
     * what differed was what the setter is expected to DO on each side.
     *
     * cat_set_frequency_forced() + ui_update_frequency() from the httpd task is
     * the established pattern - the set_freq action above does exactly this,
     * and for the same reason: do not wait to be told by the FA poll. */
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "wspr_dial_hz"))) {
        const uint32_t dial = (uint32_t)it->valuedouble;
        const bool changed = (dial != settings_get_wspr_dial_hz());
        settings_set_wspr_dial_hz(dial);
        /* ⛔ ONLY WHILE THE WSPR RECEIVER RUNS (operator, 2026-11-26; a test
         * retuned the radio with the FT8 page open). The same rule as the
         * WSPR hop, which had this exact fault (Dirk DK7CVD, 2026-09-10:
         * WSPR frequencies set during FT8). Otherwise the dial is only stored;
         * the WSPR page's own dial push applies it when the page is entered. */
        if (changed && dial && wspr_rx_running()) {
            wspr_rx_wf_floor_reset();      /* the new band has its own noise floor */
            cat_set_frequency_forced(dial);
            ui_update_frequency(dial);
            ESP_LOGW(TAG, "WSPR dial set to %lu Hz from the web - radio retuned",
                     (unsigned long)dial);
        } else if (changed && dial) {
            ESP_LOGI(TAG, "WSPR dial set to %lu Hz from the web - stored; WSPR is not running, radio not retuned",
                     (unsigned long)dial);
        }
    }
    /* wspr_net_en was in the GET but had NO POST case - the browser would have
     * shown it, accepted a change and silently dropped it. That is precisely
     * the swr_limit_x10 bug the v1.6.0 parity pass found; caught here by
     * diffing the surfaces before adding the form row, not after. */
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "wspr_net_en")))
        settings_set_wspr_net_en(cJSON_IsTrue(it));
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "wspr_pa_reduce")))
        settings_set_wspr_pa_reduce(cJSON_IsTrue(it));
    bool wspr_sched_dirty = false;
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "wspr_tx_en"))) {
        settings_set_wspr_tx_en(cJSON_IsTrue(it));
        wspr_sched_dirty = true;
    }
    /* The schedule is two plain counts now - transmit this many cycles, then
     * receive this many, repeating - so these are RANGES rather than the exact
     * allow-list "1 in N" needed. That allow-list existed because a value
     * outside the dropdown became a period nobody chose; a count cannot do
     * that, it just is what it says. tx 0 is receive-only; rx is never 0,
     * which would key the radio continuously (see settings.h). */
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "wspr_tx_cycles"))) {
        int v = it->valueint;
        if (v >= 0 && v <= 4) { settings_set_wspr_tx_cycles((uint8_t)v); wspr_sched_dirty = true; }
    }
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "wspr_rx_cycles"))) {
        int v = it->valueint;
        if (v >= 1 && v <= 20) { settings_set_wspr_rx_cycles((uint8_t)v); wspr_sched_dirty = true; }
    }
    /* Re-roll which cycle transmits next, or the TX countdown goes on
     * describing the previous setting until the next cycle boundary - up to two
     * minutes of a page contradicting the switch that was just moved. Both
     * values are passed in rather than re-read: this is the httpd task. */
    if (wspr_sched_dirty)
        wspr_rx_tx_schedule_reset(settings_get_wspr_tx_en(),
                                  settings_get_wspr_tx_cycles(),
                                  settings_get_wspr_rx_cycles());
    /* "40,30,20" -> mask, matched against the device's own table so an unknown
       name is ignored rather than guessed at. Hopping follows the same rule the
       Tab5 uses: on when more than one band is selected. */
    if (cJSON_IsString(it = cJSON_GetObjectItem(root, "wspr_hop_bands"))) {
        const char *txt = cJSON_GetStringValue(it);
        int nb = 0;
        const wspr_band_t *bl = wspr_bands(&nb);
        uint16_t mask = 0;
        char tmp[96];
        snprintf(tmp, sizeof(tmp), "%s", txt ? txt : "");
        for (char *tok = strtok(tmp, ","); tok; tok = strtok(NULL, ",")) {
            while (*tok == ' ') tok++;
            char *e = tok + strlen(tok);
            while (e > tok && (e[-1] == ' ' || e[-1] == 'm' || e[-1] == 'M')) *--e = 0;
            for (int i = 0; i < nb && i < 16; i++)
                if (strcasecmp(tok, bl[i].name) == 0) {
                    /* A name the radio does not have is ignored, not set -
                     * the Tab5 cannot tick such a band at all, so accepting
                     * it here would let the browser arm a hop to a band that
                     * can never be tuned. The bit index stays an index into
                     * the FULL table either way (wspr_bands_available returns
                     * indices into it), so the mask stays compatible. */
                    if (cat_radio_has_band(bl[i].name)) mask |= (uint16_t)(1u << i);
                    break;
                }
        }
        settings_set_wspr_hop_mask(mask);
        settings_set_wspr_hop_en(__builtin_popcount(mask) > 1);
    }
    /* "20,40,15" -> FT8 hop mask. Same parsing and the same radio check as
       wspr_hop_bands: a band the radio does not have is ignored, not set. */
    if (cJSON_IsString(it = cJSON_GetObjectItem(root, "ft8_hop_bands"))) {
        const char *txt = cJSON_GetStringValue(it);
        uint16_t mask = 0;
        char tmp[96];
        snprintf(tmp, sizeof(tmp), "%s", txt ? txt : "");
        for (char *tok = strtok(tmp, ","); tok; tok = strtok(NULL, ",")) {
            while (*tok == ' ') tok++;
            char *e = tok + strlen(tok);
            while (e > tok && (e[-1] == ' ' || e[-1] == 'm' || e[-1] == 'M')) *--e = 0;
            for (int i = 0; i < ft8_hop_band_count(); i++)
                if (strcasecmp(tok, ft8_hop_band_name(i)) == 0) {
                    if (cat_radio_has_band(ft8_hop_band_name(i))) mask |= (uint16_t)(1u << i);
                    break;
                }
        }
        settings_set_ft8_hop_mask(mask);
    }
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "ft8_hop_minutes"))
        && ft8_hop_dwell_valid(it->valueint))
        settings_set_ft8_hop_dwell_min((uint8_t)it->valueint);
    /* Through the page's setter, not settings_ directly: it also repaints the
     * Tab5's TXCQ button. */
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "ft8_cq_period")))
        ft8_screen_view_set_cq_parity(it->valueint);
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "ft8_hop_cq_split")))
        settings_set_ft8_hop_cq_split(cJSON_IsTrue(it));
    /* WSPR stay in minutes, even, 2..60; stored as 2-minute cycles. */
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "wspr_hop_minutes"))
        && it->valueint >= 2 && it->valueint <= 60 && (it->valueint % 2) == 0)
        settings_set_wspr_hop_stay_cycles((uint8_t)(it->valueint / 2));
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "wspr_tx_dbm"))) {
        int v = it->valueint;
        /* Clamped to 0..37, which is what BOTH dropdowns can display - not
         * WSPR's own 0..60. A value neither UI can show is the silent-state
         * trap this file warns about elsewhere: the setting would hold 43 while
         * every screen said something else.
         *
         * ⚠ 37 is the QMX's full output, and the 33 ceiling that was here
         * yesterday was a MISTAKE, corrected the same day: this figure is a
         * DECLARED power published to wsprnet, it does not command the radio,
         * so capping it could only prevent an honest declaration - never a 5 W
         * transmission. Protection lives in the PA-voltage guard (#290), which
         * measurably takes 5.4 W to 1.6 W. */
        if (v < 0)  v = 0;
        if (v > 37) v = 37;
        /* ⛔ AND APPLY IT, the same as the Tab5 dropdown does. Sibling of the
         * wspr_dial_hz gap above, found by sweeping it rather than from a
         * report. ui.c's wspr_pa_cal_apply_and_show() calls
         * wspr_pa_apply_declared_dbm() on every change; this handler stored the
         * figure and stopped - so declaring a different power from the browser
         * while WSPR ran left the radio at the voltage calibrated for the OLD
         * one, and every spot went to wsprnet declaring the new one. Declared
         * power that does not match what the finals are fed is the same fault
         * John W5JSS reported as "2 W instead of 1 W", reachable with nothing
         * broken at all.
         *
         * Only on a change: the function is also the drawer-refresh path and
         * writing on every POST would re-send the voltage for any unrelated
         * setting saved from the same form. */
        const bool dbm_changed = ((int8_t)v != settings_get_wspr_tx_dbm());
        settings_set_wspr_tx_dbm((int8_t)v);
        if (dbm_changed) wspr_pa_apply_declared_dbm((int8_t)v);
    }

    cJSON *cq = cJSON_GetObjectItem(root, "cq");
    if (cJSON_IsObject(cq)) {
        cJSON *msgs = cJSON_GetObjectItem(cq, "msg");
        if (cJSON_IsArray(msgs)) {
            int n = cJSON_GetArraySize(msgs);
            for (int i = 0; i < n && i < 3; i++) {
                const char *m = cJSON_GetStringValue(cJSON_GetArrayItem(msgs, i));
                if (m) settings_set_cq_msg((uint8_t)i, m);
            }
        }
        if (cJSON_IsNumber(it = cJSON_GetObjectItem(cq, "sel")))
            settings_set_cq_sel((uint8_t)it->valuedouble);
        if (cJSON_IsNumber(it = cJSON_GetObjectItem(cq, "max_calls")))
            settings_set_cq_max_calls((uint8_t)it->valuedouble);
        if (cJSON_IsNumber(it = cJSON_GetObjectItem(cq, "listen_every")))
            settings_set_cq_listen_every((uint8_t)it->valuedouble);
    }

    // Filters are one NVS blob, so read-modify-write the whole struct.
    cJSON *f = cJSON_GetObjectItem(root, "filters");
    if (cJSON_IsObject(f)) {
        SETTINGS_ON_HEAP(cur);
        settings_load_all(cur);
        ft8_filters_t nf = cur->ft8_filters;
        const char *keys[2] = { "incl", "excl" };
        for (int k = 0; k < 2; k++) {
            cJSON *arr = cJSON_GetObjectItem(f, keys[k]);
            if (!cJSON_IsArray(arr)) continue;
            for (int i = 0; i < 2 && i < cJSON_GetArraySize(arr); i++) {
                cJSON *o = cJSON_GetArrayItem(arr, i);
                if (!cJSON_IsObject(o)) continue;
                bool *en  = k ? &nf.excl_en[i]   : &nf.incl_en[i];
                char *txt = k ? nf.excl_text[i]  : nf.incl_text[i];
                cJSON *e = cJSON_GetObjectItem(o, "en");
                if (cJSON_IsBool(e)) *en = cJSON_IsTrue(e);
                const char *t = cJSON_GetStringValue(cJSON_GetObjectItem(o, "text"));
                if (t) snprintf(txt, FT8_FILTER_TEXT_LEN, "%s", t);
            }
        }
        #define BOOLF(name, field) do { cJSON *b = cJSON_GetObjectItem(f, name); \
            if (cJSON_IsBool(b)) nf.field = cJSON_IsTrue(b); } while (0)
        BOOLF("excl_worked_before", excl_worked_before);
        BOOLF("excl_plain_cq",      excl_plain_cq);
        BOOLF("incl_cq_only",       incl_cq_only);
        BOOLF("cq_show_others",     cq_show_others);
        BOOLF("hide_worked_before", hide_worked_before);
        BOOLF("robot_skip_directed_cq", robot_skip_directed_cq);
        BOOLF("tap_auto_work",      tap_auto_work);
        BOOLF("keep_calling_busy",  keep_calling_busy);
        BOOLF("skip_tx1",           skip_tx1);
        BOOLF("auto_pileup",        auto_pileup);
        BOOLF("cq_manual_pick",     cq_manual_pick);
        BOOLF("robot_en",           robot_en);
        BOOLF("roster_only_wanted", roster_only_wanted);
        BOOLF("roster_lotw_only",   roster_lotw_only);
        BOOLF("roster_new_calls",   roster_new_calls);
        BOOLF("roster_rr73_cq",     roster_rr73_cq);
        BOOLF("roster_wavelog",     roster_wavelog);   // off->on pulls at once (wavelog_task)
        #undef BOOLF
        if (cJSON_IsNumber(it = cJSON_GetObjectItem(f, "robot_priority")))
            nf.robot_priority = (uint8_t)it->valuedouble;
        if (cJSON_IsNumber(it = cJSON_GetObjectItem(f, "roster_wanted")))
            nf.roster_wanted = it->valuedouble ? 1 : 0;
        if (cJSON_IsNumber(it = cJSON_GetObjectItem(f, "roster_band_mode")))
            nf.roster_band_mode = it->valuedouble ? 1 : 0;
        if (cJSON_IsNumber(it = cJSON_GetObjectItem(f, "roster_sub_groups")))
            nf.roster_sub_groups = (uint8_t)((int)it->valuedouble & 0xFF);
        settings_set_ft8_filters(&nf);
    }

    #define BOOLTOP(name, setter) do { cJSON *b = cJSON_GetObjectItem(root, name); \
        if (cJSON_IsBool(b)) setter(cJSON_IsTrue(b)); } while (0)
    BOOLTOP("spots_en",          settings_set_spots_en);
    BOOLTOP("rbn_en",            settings_set_rbn_en);
    BOOLTOP("spotmap_en",        settings_set_spotmap_en);
    BOOLTOP("cluster_en",        settings_set_cluster_en);
    BOOLTOP("sota_en",           settings_set_sota_en);
    BOOLTOP("ota_autodl",        settings_set_ota_autodl);
    BOOLTOP("spots_mode_filter", settings_set_spots_mode_filter);
    BOOLTOP("psk_rx_en",         settings_set_psk_rx_en);
    BOOLTOP("bt_mouse_en",       settings_set_bt_mouse_en);
    BOOLTOP("pskreporter_en",    settings_set_pskreporter_en);
    BOOLTOP("greylist_en",       settings_set_greylist_en);
    /* T159 follow-up (Ralph DL1HR): which CW macro set is active - 0 General,
     * 1 Contest. Same field the Tab5's own toggle writes; the web CW page
     * needs it to switch which six buttons it is showing/editing. */
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "cw_msg_set")))
        settings_set_cw_msg_set((uint8_t)(it->valueint != 0));
    /* Contest name/ID, written onto every CW QSO the Tab5 logs while it is
     * non-empty (see adif_qso_t.contest_name) - Gyula HA3HZ's contest log had
     * no way to record what the contest WAS. Empty string clears it, same as
     * every other optional text field here. */
    if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(root, "cw_contest_name"))))
        settings_set_cw_contest_name(s);
    BOOLTOP("tx_band_guard_off", settings_set_tx_band_guard_off);
    BOOLTOP("tx_subnet_interlock", settings_set_tx_subnet_interlock);
    BOOLTOP("qmx_gps",           settings_set_qmx_gps);
    // Fox/Hound: 0 off, 1 guided, 2 automatic. A number rather than a bool
    // because it is a ladder, not a switch - see ft8_hound.h.
    {
        cJSON *hm = cJSON_GetObjectItem(root, "hound_mode");
        if (cJSON_IsNumber(hm)) settings_set_hound_mode((uint8_t)hm->valuedouble);
    }
    // Simulation mode over the web. Added so the Fox/Hound work could be tested
    // with the radio switched off and nobody at the Tab5, and it earns its keep
    // generally: this is the one setting that makes TX SAFER (ft8_tx.c's interlock
    // sends not one CAT byte while it is on), so remote practice needs no trust.
    BOOLTOP("sim_mode_en",       settings_set_sim_mode_en);
    BOOLTOP("cw_decode_en", settings_set_cw_decode_en);
    BOOLTOP("log_view_all", settings_set_log_view_all);
    // Rows of decoded CW, 2 or 4 (Bryan N0LUF). A number, not a switch, and
    // the setter refuses anything else.
    {
        cJSON *cr = cJSON_GetObjectItem(root, "cw_decode_rows");
        if (cJSON_IsNumber(cr)) settings_set_cw_decode_rows((uint8_t)cr->valuedouble);
    }
    BOOLTOP("distance_in_miles", settings_set_distance_in_miles);
    BOOLTOP("field_day_en",      settings_set_field_day_en);
    if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(root, "fd_class"))))   settings_set_fd_class(s);
    if ((s = cJSON_GetStringValue(cJSON_GetObjectItem(root, "fd_section")))) settings_set_fd_section(s);
    // Mirror it into the live UI too, or the pill only changes on the next boot.
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "rit_pill_show"))) {
        bool v = cJSON_IsTrue(it);
        settings_set_rit_pill_show(v);
        ui_set_rit_pill_show(v);
    }
    /* #298. Live as well as stored, same reason as the pill above. */
    if (cJSON_IsBool(it = cJSON_GetObjectItem(root, "still_view"))) {
        bool v = cJSON_IsTrue(it);
        settings_set_still_view(v);
        ui_set_still_view(v);
    }
    // Spur suppression, like IQ balance below, is a live DSP path as well as a
    // stored value - set both or the control does nothing until the next boot.
    // 0=off 1=subtract 2=interpolate.
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "spur_mode"))) {
        int v = it->valueint;
        if (v < 0 || v > 2) v = 0;
        settings_set_spur_mode((uint8_t)v);
        spur_map_set_mode((spur_mode_t)v);
    }
    #undef BOOLTOP

    // IQ balance is a live DSP path as well as a stored flag - set both, exactly
    // as the drawer switch does, or the setting and the behaviour disagree until
    // the next boot.
    cJSON *iq = cJSON_GetObjectItem(root, "iq_enabled");
    if (cJSON_IsBool(iq)) { iq_balance_set_enabled(cJSON_IsTrue(iq)); settings_set_iq_enabled(cJSON_IsTrue(iq)); }

    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "qmx_vol_db"))) {
        uint8_t db = (uint8_t)it->valuedouble;
        if (db > CAT_AF_GAIN_DB_MAX) db = CAT_AF_GAIN_DB_MAX;
        settings_set_qmx_vol_db(db);
        // AG is in 0.25 dB steps - the slider's own conversion. Sending dB here
        // would set the radio to a quarter of what the browser asked for.
        cat_request_af_gain((uint16_t)(db * 4));
        cat_sidetone_mirror_from_af_gain((uint16_t)(db * 4));
    }
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "cw_send_wpm")))
        settings_set_cw_send_wpm((uint8_t)(it->valuedouble < 0 ? 0 : it->valuedouble > 40 ? 40 : it->valuedouble));
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "cw_tx_offset_hz")))
        settings_set_cw_tx_offset_hz((int16_t)it->valuedouble);   // clamps internally
    // RF gain is NOT stored on our side at all - it lives in the radio, per
    // band, and we only ever relay it. Storing a copy would let the browser
    // replay another band's value onto this one.
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "qmx_rf_gain_db"))) {
        int db = (int)it->valuedouble;
        if (db < 0) db = 0;
        if (db > CAT_RF_GAIN_DB_MAX) db = CAT_RF_GAIN_DB_MAX;
        cat_request_rf_gain((uint8_t)db);
        ui_flat_mode_reset();   // the noise floor just moved
    }
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "bandplan_region")))
        settings_set_bandplan_region((uint8_t)it->valuedouble);

    /* PORT.A: drive only the selected relay pin. The setter re-configures the
     * pads, so this takes effect on this request and not at the next boot -
     * which matters, because the whole point of turning it on is to STOP
     * driving a pin that something else is connected to. */
    { cJSON *b = cJSON_GetObjectItem(root, "relay_solo_pin");
      if (cJSON_IsBool(b)) settings_set_gpio_relay_solo(cJSON_IsTrue(b)); }

    // CW pitch and the IF trim: live setter AND NVS, same as the drawer's sliders -
    // ui_set_* do both, and ui_set_cw_pitch_hz also pushes the QMX's own CW centre.
    // Both clamp internally, so a hand-written value cannot put the display out of
    // step with the radio.
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "cw_pitch_hz"))) {
        ui_set_cw_pitch_hz((uint16_t)it->valuedouble);
        ui_flat_mode_reset();          // the CW carrier just moved in the passband
    }
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "if_cal_hz")))
        ui_set_cw_cal_hz((int16_t)it->valuedouble);
    /* T90's SSB low-cut trim. No live apply: sb_tune_feed() reads the setting
     * on every frame, so a change takes effect on the next press. */
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "sb_lowcut_hz")))
        settings_set_sb_lowcut_hz((uint16_t)it->valuedouble);   // clamps 0..600

    // Battery care. status.c re-reads the config on every poll, so storing it is
    // enough - there is nothing to apply live.
    { cJSON *b = cJSON_GetObjectItem(root, "charge_limit_en");
      if (cJSON_IsBool(b)) settings_set_charge_limit_en(cJSON_IsTrue(b)); }
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "charge_limit_pct")))
        settings_set_charge_limit_pct((uint8_t)it->valuedouble);   // clamps 50..100

    /* RX audio. ⛔ EACH ONE WRITES THE SETTING **AND** APPLIES IT LIVE, which
     * is what ui/resource_mgmt_modal.c's sliders do and for the reason stated
     * there: the DSP holds its own copy and would otherwise not hear the
     * change until the next boot. Persisting alone would be a control that
     * looks saved and does nothing - the same failure the SWR limit below had,
     * and the reason that comment exists.
     *
     * ⚠ NOT /api/cmd's "rxaudio" action, which is the dev tuning path and is
     * explicitly RAM-only. These are the operator's persisted settings.
     *
     * Values are clamped to the ranges settings.h documents before being
     * applied, so a hand-written number cannot put the DSP somewhere it does
     * not expect. */
    {
        cJSON *ra = cJSON_GetObjectItem(root, "rxaudio");
        if (cJSON_IsObject(ra)) {
            cJSON *v;
            #define RA_CLAMP(x, lo, hi) ((x) < (lo) ? (lo) : ((x) > (hi) ? (hi) : (x)))
            if (cJSON_IsNumber(v = cJSON_GetObjectItem(ra, "gain_d10"))) {
                int g = RA_CLAMP((int)v->valuedouble, 5, 150);
                settings_set_rxaud_gain_d10((uint8_t)g);
                rx_audio_set_agc_gain_max((float)g * 10.0f);
            }
            if (cJSON_IsNumber(v = cJSON_GetObjectItem(ra, "am_bw_hz"))) {
                /* RF width in, half-bandwidth stored - same convention as the
                 * Tab5's own picker. settings clamps to 20..48 (x100 Hz). */
                int half = (int)v->valuedouble / 2;
                rx_audio_set_am_half_bw_hz(half);
                settings_set_rxaud_am_half_bw_h100((uint8_t)(half / 100));
            }
            if (cJSON_IsNumber(v = cJSON_GetObjectItem(ra, "pan_width_x10"))) {
                int w = RA_CLAMP((int)v->valuedouble, 0, 30);
                settings_set_rxaud_pan_width_x10((uint8_t)w);
                rx_audio_set_pan_width((float)w / 10.0f);
            }
            if (cJSON_IsNumber(v = cJSON_GetObjectItem(ra, "pan_blend_x100"))) {
                int b = RA_CLAMP((int)v->valuedouble, 0, 50);
                settings_set_rxaud_pan_blend_x100((uint8_t)b);
                rx_audio_set_pan_blend((float)b / 100.0f);
            }
            if (cJSON_IsNumber(v = cJSON_GetObjectItem(ra, "pan_ovlp_x100"))) {
                int o = RA_CLAMP((int)v->valuedouble, 0, 100);
                settings_set_rxaud_pan_ovlp_x100((uint8_t)o);
                rx_audio_set_pan_overlap((float)o / 100.0f);
            }
            if (cJSON_IsNumber(v = cJSON_GetObjectItem(ra, "agc_attack_ms"))) {
                int a = RA_CLAMP((int)v->valuedouble, 1, 50);
                settings_set_rxaud_agc_attack_ms((uint8_t)a);
                rx_audio_set_agc_attack_ms((uint8_t)a);
            }
            if (cJSON_IsNumber(v = cJSON_GetObjectItem(ra, "agc_release_ms"))) {
                int r = RA_CLAMP((int)v->valuedouble, 10, 500);
                settings_set_rxaud_agc_release_ms((uint16_t)r);
                rx_audio_set_agc_release_ms((uint16_t)r);
            }
            if (cJSON_IsBool(v = cJSON_GetObjectItem(ra, "agc_off"))) {
                bool off = cJSON_IsTrue(v);
                settings_set_rxaud_agc_off(off);
                rx_audio_set_agc_off(off);
            }
            /* ⛔ AN ESCAPE HATCH, NOT A PREFERENCE - two operators lost all
             * audio to the headphone auto-mute after v1.16.4. It is on the
             * Tab5 so a user with no sound can reach it there; it is here so
             * they can reach it from a phone. Applies immediately. */
            /* ⚠ TURNING IT ON NEEDS A RESTART and the caller must be told,
               not left to discover it. The codec is opened at boot, before
               the USB host takes the DMA RAM, so a mid-session enable cannot
               open it safely - see rx_audio_set_enabled(). Switching OFF
               takes effect at once. */
            if (cJSON_IsBool(v = cJSON_GetObjectItem(ra, "en"))) {
                bool want = cJSON_IsTrue(v);
                settings_set_rx_audio_en(want);
                rx_audio_set_enabled(want);
                /* How a caller DETECTS the restart requirement without a
                   second field to keep in step: read the group back. "en"
                   reports the live audio path, so a POST of true followed by
                   a GET of false means "stored, waiting for a restart". The
                   Tab5 also toasts it. */
            }
            if (cJSON_IsNumber(v = cJSON_GetObjectItem(ra, "vol"))) {
                int vol = v->valueint;
                if (vol < 0) vol = 0;
                if (vol > 100) vol = 100;
                settings_set_rx_audio_vol((uint8_t)vol);
                rx_audio_set_volume((uint8_t)vol);
            }
            /* CW audio peak filter, Hz at -3 dB; 0 = off. Live - the audio
             * chain rebuilds it on its next retune, within a frame. */
            if (cJSON_IsNumber(v = cJSON_GetObjectItem(ra, "cw_peak_hz"))) {
                int hz = v->valueint;
                if (hz < 0)    hz = 0;
                if (hz > 1000) hz = 1000;
                settings_set_cw_peak_hz((uint16_t)hz);
                rx_audio_set_cw_peak_hz((uint16_t)hz);
            }
            if (cJSON_IsBool(v = cJSON_GetObjectItem(ra, "hp_mute_en"))) {
                settings_set_hp_mute_en(cJSON_IsTrue(v));
                ESP_LOGI(TAG, "web: headphone auto-mute -> %s",
                         cJSON_IsTrue(v) ? "ON" : "OFF (speaker always on)");
            }
            #undef RA_CLAMP
        }
    }

    // SWR protection limit. This was in the GET and in the browser's form but had
    // no case here, so the field looked editable, looked saved, and was dropped -
    // the worst possible failure for a control whose whole job is to stop a
    // transmit into a bad antenna. Clamped rather than trusted: 0 is off, and
    // anything else is held inside the range the Tab5's own dropdown offers, so a
    // hand-written value cannot disable protection by being absurd.
    if (cJSON_IsNumber(it = cJSON_GetObjectItem(root, "swr_limit_x10"))) {
        int v = (int)it->valuedouble;
        if (v != 0) {
            if (v < 20) v = 20;
            if (v > 40) v = 40;
        }
        settings_set_swr_limit_x10((uint8_t)v);
        ESP_LOGI(TAG, "web: SWR protection -> %d.%d:1", v / 10, v % 10);
    }

    // Display & waterfall: every write does what the drawer's own control does -
    // the LIVE call and the NVS setter together, or the screen and the stored
    // value disagree until the next boot.
    cJSON *disp = cJSON_GetObjectItem(root, "display");
    if (cJSON_IsObject(disp)) {
        cJSON *v;
        if (cJSON_IsNumber(v = cJSON_GetObjectItem(disp, "wf_black_db"))) {
            render_waterfall_set_black_level((float)v->valuedouble);
            settings_set_wf_black_db((float)v->valuedouble);
        }
        if (cJSON_IsNumber(v = cJSON_GetObjectItem(disp, "wf_contrast_db"))) {
            render_waterfall_set_contrast_db((float)v->valuedouble);
            settings_set_wf_contrast_db((float)v->valuedouble);
        }
        if (cJSON_IsNumber(v = cJSON_GetObjectItem(disp, "wf_floor_blend"))) {
            int pct = (int)v->valuedouble;
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            render_waterfall_set_floor_blend((float)pct / 100.0f);
            settings_set_wf_floor_blend((uint8_t)pct);
        }
        /* Waterfall rate, rows/s. "wf_speed_mult" is still accepted because
           saved config files and any older client speak it - a 1..4x multiplier
           is 10..40 rows/s, so the conversion is exact and no caller breaks. */
        int wf_rows = -1;
        if (cJSON_IsNumber(v = cJSON_GetObjectItem(disp, "wf_rows_per_s"))) {
            wf_rows = (int)v->valuedouble;
        } else if (cJSON_IsNumber(v = cJSON_GetObjectItem(disp, "wf_speed_mult"))) {
            int m = (int)v->valuedouble;
            if (m < 1) m = 1;
            if (m > 4) m = 4;
            wf_rows = m * 10;
        }
        if (wf_rows >= 0) {
            /* 0 = off. See render_set_waterfall_rows_per_s() for why the floor
             * of 1 was removed: 1 row/s still redraws the whole carpet when it
             * shifts, so it could not answer "does the spectrum run free
             * without the waterfall". */
            if (wf_rows > 40) wf_rows = 40;
            /* Apply AND store, same as every slider in this block - storing
               alone leaves the live waterfall on the old value until reboot. */
            render_set_waterfall_rows_per_s((uint8_t)wf_rows);
            settings_set_wf_rows_per_s((uint8_t)wf_rows);
            ui_sync_wf_rate_controls();
        }
        /* Spectrum peak hold, seconds; 0 = off. Applied live - there is
         * nothing to restart, the buffers are built on the next push. */
        if (cJSON_IsNumber(v = cJSON_GetObjectItem(disp, "peak_hold_s"))) {
            int sec = v->valueint;
            if (sec < 0)  sec = 0;
            if (sec > 60) sec = 60;
            settings_set_spec_peak_s((uint8_t)sec);
            ui_set_peak_hold_s((uint8_t)sec);
        }
        if (cJSON_IsNumber(v = cJSON_GetObjectItem(disp, "wf_window"))) {
            uint8_t idx = (uint8_t)v->valuedouble; if (idx > 2) idx = 0;
            dsp_set_window(idx);
            settings_set_wf_window(idx);
        }
        if (cJSON_IsNumber(v = cJSON_GetObjectItem(disp, "colormap"))) {
            uint8_t idx = (uint8_t)v->valuedouble; if (idx > 3) idx = 0;
            render_waterfall_set_colormap(idx);
            settings_set_colormap_idx(idx);
        }
        if (cJSON_IsNumber(v = cJSON_GetObjectItem(disp, "brightness"))) {
            int pct = (int)v->valuedouble;
            // Floor at 10: a remote hand setting 0 turns the screen off with the
            // operator maybe not at the device - the drawer's slider has the
            // same floor for the same reason.
            if (pct < 10) pct = 10;
            if (pct > 100) pct = 100;
            display_set_brightness(pct);
            settings_set_brightness_pct((uint8_t)pct);
        }
        if (cJSON_IsNumber(v = cJSON_GetObjectItem(disp, "sleep_min")))
            settings_set_display_sleep_min((uint8_t)v->valuedouble);
        // 180-degree flip, for a Tab5 mounted upside down. Live + stored, like the
        // drawer's own toggle: LVGL rotation and the touch map follow together, so
        // it is reversible from either screen.
        if (cJSON_IsBool(v = cJSON_GetObjectItem(disp, "flip"))) {
            bool fl = cJSON_IsTrue(v);
            display_set_flipped(fl);
            settings_set_display_flip(fl);
            ESP_LOGI(TAG, "web: display flip %s", fl ? "on" : "off");
        }
        cJSON *jmin = cJSON_GetObjectItem(disp, "db_min");
        cJSON *jmax = cJSON_GetObjectItem(disp, "db_max");
        if (cJSON_IsNumber(jmin) || cJSON_IsNumber(jmax)) {
            float mn = cJSON_IsNumber(jmin) ? (float)jmin->valuedouble : c_cur_db_min();
            float mx = cJSON_IsNumber(jmax) ? (float)jmax->valuedouble : c_cur_db_max();
            if (mx > mn + 10.0f) {          // a 10 dB floor keeps the scale sane
                ui_set_db_range(mn, mx);
                settings_set_db_min(mn);
                settings_set_db_max(mx);
            }
        }
        /* ⛔ STORING IT IS NOT APPLYING IT. This used to call
         * settings_set_ema_alpha() alone, under a comment claiming "the render
         * task reads it live" - it does not. The setter writes s_pending and
         * marks dirty; only main.c's boot-time render_set_ema_alpha() ever
         * reached the pipeline. So smoothing changed from the browser moved
         * the BROWSER's own trace (it reads wf.ema_pct from /api/status) and
         * left the Tab5 drawing on the old coefficient until a reboot. Found
         * 2026-10-24 while inverting the control for Sam W7STF; it is the
         * mirror of the "applied but never stored" class this file records
         * elsewhere, and the Tab5 drawer callback has always done both.
         *
         * `smooth_pct` is the operator-facing name (higher is smoother) and
         * `ema_pct` the raw coefficient. If a payload carries both, the
         * operator-facing one is applied last and wins. */
        bool ema_set = false;
        float a = 0.0f;
        if (cJSON_IsNumber(v = cJSON_GetObjectItem(disp, "ema_pct"))) {
            a = (float)v->valuedouble / 100.0f;
            ema_set = true;
        }
        if (cJSON_IsNumber(v = cJSON_GetObjectItem(disp, "smooth_pct"))) {
            a = (float)(100.0 - v->valuedouble) / 100.0f;
            ema_set = true;
        }
        if (ema_set) {
            /* ⛔ THE FLOOR IS 0.05, NOT 0. alpha 0 is not "maximum smoothing",
             * it is a trace that never takes a new sample again - frozen, and
             * indistinguishable from a dead spectrum. The Tab5 slider stops at
             * 95% smoothing for this reason; smooth_pct 100 from the API lands
             * on the same place rather than on a frozen picture. */
            if (a < 0.05f) a = 0.05f;
            if (a > 1.0f)  a = 1.0f;
            settings_set_ema_alpha(a);
            render_set_ema_alpha(a);        // the part that was missing
            ui_sync_smoothing_controls();   // and the drawer must follow
        }
    }

    // WiFi: SSID and password together, and only when a password is actually
    // supplied - the GET never returns one, so an empty field means "unchanged",
    // not "erase it". This is how a second network gets added from a laptop.
    const char *ssid = cJSON_GetStringValue(cJSON_GetObjectItem(root, "wifi_ssid"));
    const char *pass = cJSON_GetStringValue(cJSON_GetObjectItem(root, "wifi_pass"));
    if (ssid && ssid[0] && pass && pass[0]) {
        panadapter_wifi_update_credentials(ssid, pass);
    } else if (ssid && ssid[0]) {
        /* ⛔ A BLANK PASSWORD MUST NOT SILENTLY DISCARD THE SSID.
         *
         * Randy N4OPI, 2026-09-24: "If I enter a different known network in the
         * field Network Name and save ... it is not saved. Returning to the
         * settings page shows the previous setting."
         *
         * The old condition required BOTH fields, while the password field's
         * own help text says to leave it blank to keep the stored one. So
         * switching to a network the Tab5 already knows - the exact case the
         * remembered list exists for - did nothing at all, with no error and
         * no log line. The page then re-read the unchanged SSID from the GET,
         * which is the "shows the previous setting" he saw.
         *
         * A remembered network already has a password in NVS, so use it. An
         * SSID nobody has a password for is still refused, but now it SAYS so
         * rather than failing silently - a settings screen that accepts input
         * and discards it is worse than one that rejects it.
         *
         * ⛔ ONLY WHEN IT ACTUALLY CHANGED. The form is built from the GET, so
         * wifi_ssid is present and populated in EVERY settings save -
         * brightness, a WSPR option, anything. Comparing against the stored
         * SSID first is what stops each of those from cycling the connection
         * and dropping the very browser doing the saving. */
        char cur_ssid[33] = { 0 }, cur_pass[65] = { 0 };
        settings_get_wifi_creds(cur_ssid, cur_pass, NULL);
        if (strcmp(ssid, cur_ssid) != 0) {
            static EXT_RAM_BSS_ATTR wifi_known_t kn[WIFI_KNOWN_MAX];
            int n = settings_wifi_known_get(kn, WIFI_KNOWN_MAX);
            const char *stored = NULL;
            for (int i = 0; i < n; i++)
                if (strcmp(kn[i].ssid, ssid) == 0) { stored = kn[i].pass; break; }
            if (stored) {
                ESP_LOGI(TAG, "web: switching to remembered network '%s' "
                              "(no password typed - using the stored one)", ssid);
                panadapter_wifi_reconnect(ssid, stored);
            } else {
                ESP_LOGW(TAG, "web: '%s' is not a remembered network and no "
                              "password was typed - SSID not applied", ssid);
            }
        }
    }

    // Preferred network. Only touched when the form carries the field at all
    // (same convention as wifi_ip below it) - an empty string IS meaningful
    // here too, and clears the preference back to today's strongest-signal
    // fallback.
    //
    // Applied immediately afterwards, not only at the next boot: the preference
    // was unobservable until a reboot in v1.16.3, which is most of why it read
    // as "the Web UI config is ignored". See panadapter_wifi_apply_preferred().
    {
        cJSON *pf = cJSON_GetObjectItem(root, "wifi_prefer_ssid");
        if (cJSON_IsString(pf)) {
            settings_set_wifi_preferred_ssid(pf->valuestring);
            panadapter_wifi_apply_preferred();
        }
    }

    // Static IP. Only touched when the form actually carries wifi_ip, AND the
    // value actually differs from what's already stored.
    //
    // ⛔ ONLY WHEN IT ACTUALLY CHANGED - same reason and same fix as wifi_ssid
    // just above. The form is built from the GET, so wifi_ip/mask/gw/dns ride
    // along on EVERY settings save: brightness, the preferred network, a WSPR
    // option, anything. Without this check, saving something unrelated could
    // silently re-apply (and thereby unbind) a static address the operator
    // never touched, or worse, get the WHOLE save refused with a 400 if the
    // browser's copy of the address happened to be off-subnet relative to the
    // live lease - exactly what Randy N4OPI hit 2026-09-26/27: changing only
    // the preferred network kept re-writing "(DHCP)" over his static address,
    // and one save reported "Saving..." and never returned "Saved..." at all.
    //
    // ⛔ REFUSED HERE RATHER THAN AT CONNECT TIME, and this is the only moment
    // it can be done: the check needs a live lease to compare against, and a
    // static configuration is precisely one that never asks for one. A
    // well-formed address on the wrong subnet makes the device unreachable, and
    // the web UI is the only way to undo it - so the recovery is a factory
    // reset, taking the WiFi password, callsign, memories and LoTW key with it.
    // See util/ip_guard.h.
    cJSON *sip = cJSON_GetObjectItem(root, "wifi_ip");
    if (cJSON_IsString(sip)) {
        const char *m = cJSON_GetStringValue(cJSON_GetObjectItem(root, "wifi_mask"));
        const char *g = cJSON_GetStringValue(cJSON_GetObjectItem(root, "wifi_gw"));
        const char *d = cJSON_GetStringValue(cJSON_GetObjectItem(root, "wifi_dns"));

        char cur_ip[16], cur_mask[16], cur_gw[16], cur_dns[16];
        settings_get_wifi_static(cur_ip, cur_mask, cur_gw, cur_dns);

        bool changed = strcmp(sip->valuestring, cur_ip) != 0 ||
                       strcmp(m ? m : "", cur_mask)      != 0 ||
                       strcmp(g ? g : "", cur_gw)        != 0 ||
                       strcmp(d ? d : "", cur_dns)       != 0;

        if (changed) {
            ip_guard_cfg_t want = { 0 }, lease = { 0 }, use = { 0 };
            snprintf(want.ip, sizeof(want.ip), "%s", sip->valuestring);
            if (m) snprintf(want.mask, sizeof(want.mask), "%s", m);
            if (g) snprintf(want.gw,   sizeof(want.gw),   "%s", g);
            if (d) snprintf(want.dns,  sizeof(want.dns),  "%s", d);

            bool have_lease = panadapter_wifi_get_lease(lease.ip, lease.mask,
                                                        lease.gw, lease.dns);
            ip_guard_result_t r = ip_guard_check(&want, have_lease ? &lease : NULL, &use);

            // Configuring in advance for a network the device is not on yet is
            // legitimate, so the OFF_SUBNET refusal can be overridden deliberately -
            // the browser asks first, and sends wifi_ip_force only after a yes. The
            // guard's job is to make the fatal case a decision, not to forbid it.
            // Nothing else is overridable: those are malformed, not merely remote.
            cJSON *force = cJSON_GetObjectItem(root, "wifi_ip_force");
            if (r == IP_GUARD_OFF_SUBNET && cJSON_IsTrue(force)) {
                ESP_LOGW(TAG, "static IP '%s' is off this subnet (%s) - stored "
                              "anyway, the operator confirmed it is for another "
                              "network", want.ip, lease.ip);
                r = ip_guard_check(&want, NULL, &use);   // re-run for the fill-in
            }

            if (r != IP_GUARD_OK && r != IP_GUARD_DHCP) {
                char why[256];
                ip_guard_explain(r, &want, have_lease ? &lease : NULL, why, sizeof(why));
                ESP_LOGW(TAG, "static IP '%s' refused: %s", want.ip, why);
                cJSON_Delete(root);
                // The rest of this save is abandoned on purpose. A settings POST is
                // one form; committing every other field and silently dropping the
                // network one would leave the browser showing a configuration the
                // device does not have.
                cJSON *err = cJSON_CreateObject();
                cJSON_AddBoolToObject(err, "ok", false);
                cJSON_AddStringToObject(err, "error", why);
                cJSON_AddBoolToObject(err, "off_subnet", r == IP_GUARD_OFF_SUBNET);
                char *body = cJSON_PrintUnformatted(err);
                cJSON_Delete(err);
                httpd_resp_set_type(req, "application/json");
                httpd_resp_set_status(req, "400 Bad Request");
                esp_err_t se = httpd_resp_send(req, body ? body : "{\"ok\":false}",
                                               HTTPD_RESP_USE_STRLEN);
                if (body) free(body);
                return se;
            }

            // Store what the guard RESOLVED, not what was typed: a blank mask,
            // gateway or DNS has been filled in from the live lease, which is a
            // better answer than the /24 wifi.c would otherwise have guessed.
            settings_set_wifi_static(use.ip, use.mask, use.gw, use.dns);
            if (use.ip[0]) {
                /* ⛔ BIND TO THE NETWORK THIS SAVE NAMES - do not leave it
                 * unbound "for the next successful connect".
                 *
                 * Randy N4OPI, 2026-09-28: set static settings meant for
                 * 'HomePlace', rebooted, HomePlace did not answer right away,
                 * the unit roamed to 'uBitX24' for that one boot - and the
                 * still-unbound address silently bound itself to uBitX24
                 * instead, with no warning. "Whatever network connects first"
                 * is not "the network the operator meant"; a boot-time roam
                 * (or any transient failure of the intended network) makes
                 * that gap real, not theoretical.
                 *
                 * The web form's "Network name" field IS the operator's
                 * stated intent for these settings - use it directly. Falls
                 * back to whatever is currently configured only when that
                 * field is blank (e.g. editing just the address via a config
                 * file, where wifi_ssid was never part of the same save). */
                char cur_ssid_fb[33] = { 0 }, cur_pass_fb[65];
                if (!ssid || !ssid[0])
                    settings_get_wifi_creds(cur_ssid_fb, cur_pass_fb, NULL);
                settings_set_wifi_static_ssid((ssid && ssid[0]) ? ssid : cur_ssid_fb);
            } else {
                settings_set_wifi_static_ssid("");   // cleared to DHCP - nothing to bind
            }
            ESP_LOGI(TAG, "static IP set to '%s' mask %s gw %s dns %s - takes "
                          "effect on the next connect",
                     use.ip[0] ? use.ip : "(DHCP)",
                     use.mask[0] ? use.mask : "-", use.gw[0] ? use.gw : "-",
                     use.dns[0] ? use.dns : "-");
        }
    }

    cJSON_Delete(root);
    settings_flush();

    /* The save succeeded. `warnings` names anything the device could not
     * carry out - today only the keyer speed with no radio attached - so the
     * page can say what did not happen without calling the whole save a
     * failure, which is what Randy N4OPI was shown. Absent when empty, so a
     * client that does not know the field sees exactly what it saw before. */
    httpd_resp_set_type(req, "application/json");
    if (n_warn == 0)
        return httpd_resp_send(req, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);

    cJSON *resp = cJSON_CreateObject();
    if (!resp) return httpd_resp_send(req, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
    cJSON_AddBoolToObject(resp, "ok", true);
    cJSON *arr = cJSON_AddArrayToObject(resp, "warnings");
    for (int i = 0; arr && i < n_warn; i++)
        cJSON_AddItemToArray(arr, cJSON_CreateString(warn[i]));
    char *out = cJSON_PrintUnformatted(resp);
    cJSON_Delete(resp);
    if (!out) return httpd_resp_send(req, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
    esp_err_t rc = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    free(out);
    return rc;
    #undef SET_WARN
}

// GET /api/decodes - the FT8/FT4 decode list, as the Tab5 shows it.
//
// The browser has shown nothing about who is on frequency since FT8 landed: in
// FT8 mode it pauses the spectrum and offers only the TX banner. An operator in
// another room could see that their radio was transmitting but not who was
// answering.
//
// Ordering comes from ft8_screen_sort_rows() - the SAME function the Tab5's own
// list calls - so the two cannot disagree about which station is on top. The
// display filters below are the ones from the Tab5's Filter window, applied here
// too, because a browser list that quietly ignored them would be a different
// list wearing the same name.
//
// Read-only. Nothing here can key the radio.
// Propagation feedback: who has heard US lately. A GET here also nudges a
// refresh, but psk_rx enforces the collector's own 5-minute floor, so a
// browser polling this cannot turn into abuse of a free service.
static esp_err_t psk_rx_handler(httpd_req_t *req)
{
    psk_rx_request_refresh();

    psk_rx_report_t *rep = heap_caps_malloc(sizeof(psk_rx_report_t) * PSK_RX_MAX,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!rep) return httpd_resp_send_500(req);
    int n = psk_rx_get(rep, PSK_RX_MAX);

    cJSON *root = cJSON_CreateObject();
    if (!root) { heap_caps_free(rep); return httpd_resp_send_500(req); }
    /* Narrow getters, not a qmx_settings_t: 4268 B on the httpd stack is the
     * class that crashed httpd in a1fee563. */
    cJSON_AddBoolToObject(root,   "enabled",   settings_get_psk_rx_en());
    cJSON_AddNumberToObject(root, "age_s",     psk_rx_age_s());
    {
        const char *held = psk_rx_hold_reason();
        if (held) cJSON_AddStringToObject(root, "held", held);
        int fs = psk_rx_last_fail_status();
        if (fs) cJSON_AddNumberToObject(root, "fail_status", fs);
    }
    cJSON_AddNumberToObject(root, "receivers", psk_rx_unique_receivers());
    cJSON_AddNumberToObject(root, "max_km",    psk_rx_max_distance_km());
    // Randy N4OPI: "Who Is Hearing Me: Distance is shown in km when it is
    // configured for miles. It does show up as miles in the Decode List."
    // /api/decodes carries this flag and its comment even says "Same shape as
    // /api/psk_rx's km/brg fields" - which is where the inconsistency crept in,
    // because this endpoint never had it. Sent rather than converted here so the
    // raw km stay authoritative and the browser does one conversion, exactly as
    // the decode list already does.
    cJSON_AddBoolToObject(root,   "miles",     settings_get_distance_in_miles());
    // The set may be the part that fit rather than the whole answer - see
    // psk_rx_is_truncated(). The browser must be able to say so, because a
    // partial list and a quiet band look identical on screen.
    cJSON_AddBoolToObject(root,   "truncated", psk_rx_is_truncated());
    // The window is fixed in firmware and the page had no way to state it, so
    // "I'm not sure how long the history window is" was a fair question to be
    // left with (Randy N4OPI).
    cJSON_AddNumberToObject(root, "window_h",  PSK_RX_WINDOW_S / 3600);
    // The collector serves only about the last hour, so the device builds the
    // day itself; this is where its record becomes complete (0 = not yet).
    cJSON_AddNumberToObject(root, "covered_from", (double)psk_rx_covered_from());

    cJSON *arr = cJSON_AddArrayToObject(root, "reports");
    for (int i = 0; i < n && arr; i++) {
        cJSON *o = cJSON_CreateObject();
        if (!o) break;
        cJSON_AddStringToObject(o, "call", rep[i].rx_call);
        if (rep[i].rx_grid[0]) cJSON_AddStringToObject(o, "grid", rep[i].rx_grid);
        if (rep[i].rx_dxcc[0]) cJSON_AddStringToObject(o, "dxcc", rep[i].rx_dxcc);
        if (rep[i].mode[0])    cJSON_AddStringToObject(o, "mode", rep[i].mode);
        cJSON_AddNumberToObject(o, "f", rep[i].freq_hz);
        cJSON_AddNumberToObject(o, "t", (double)rep[i].heard_unix);
        // Absent SNR is omitted rather than sent as 0 - 0 dB is a real report.
        if (rep[i].snr_db != (int16_t)-32768) cJSON_AddNumberToObject(o, "snr", rep[i].snr_db);
        if (rep[i].distance_km >= 0) {
            cJSON_AddNumberToObject(o, "km",  rep[i].distance_km);
            cJSON_AddNumberToObject(o, "brg", rep[i].bearing_deg);
        }
        cJSON_AddItemToArray(arr, o);
    }
    heap_caps_free(rep);

    char *txt = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!txt) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t e = httpd_resp_sendstr(req, txt);
    cJSON_free(txt);
    return e;
}


/* GET /api/sched - the scheduled-events list behind ui/sched_modal.c (T116).
 *
 * ⭐ ONE SOURCE, TWO SURFACES. The data layer (sched_events_get) is shared, so
 * the browser cannot show a different timeline from the glass. Only the pane
 * was Tab5-only, which is the parity gap class this project keeps re-finding.
 *
 * ⛔ THE FILTER IS NOT DONE HERE. The Tab5 pane filters All/Contests/?OTA in
 * the renderer from `is_contest`, so doing it in the query string would be a
 * second implementation of the same rule. The browser gets every row and the
 * same flag.
 *
 * sched_events_request(false) respects SCHED_TTL_S, so a page polling this
 * endpoint cannot hammer spothole - it is the same call the pane makes when it
 * opens, and it returns at once because the fetch runs on the spots task.
 *
 * ⚠ SPOTHOLE BEING DOWN IS AN ORDINARY STATE. There is no error field: the
 * three facts the page needs to tell "slow" from "empty" are `busy`, `age_s`
 * (-1 = never) and `version` (0 = never fetched), exactly as refresh() in
 * sched_modal.c uses them. Ian M0TRT asked for that when he granted API use. */
static esp_err_t sched_handler(httpd_req_t *req)
{
    /* ?force=1 is the pane's Refresh button. Without it the TTL decides, which
     * is what an ordinary page poll must get. */
    bool force = false;
    {
        char q[32];
        if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK) {
            char v[8];
            if (httpd_query_key_value(q, "force", v, sizeof v) == ESP_OK)
                force = (v[0] == '1' || v[0] == 't' || v[0] == 'y');
        }
    }
    sched_events_request(force);

    /* SCHED_MAX events are ~3.4 KB - too much for the httpd task's stack, the
     * same reason psk_rx_handler above goes to PSRAM for its report array. */
    sched_event_t *ev = heap_caps_malloc(sizeof(sched_event_t) * SCHED_MAX,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!ev) return httpd_resp_send_500(req);
    int n = sched_events_get(ev, SCHED_MAX);

    cJSON *root = cJSON_CreateObject();
    if (!root) { heap_caps_free(ev); return httpd_resp_send_500(req); }
    cJSON_AddNumberToObject(root, "age_s",   sched_events_age_s());
    cJSON_AddBoolToObject(root,   "busy",    sched_events_busy());
    cJSON_AddNumberToObject(root, "version", (double)sched_events_version());
    cJSON_AddBoolToObject(root,   "wifi",    wifi_is_connected());
    /* The device's clock, so the page's "in 2h 10m" is computed against the
     * same now the sort used. A browser clock that is minutes out would put
     * rows in NOW that the Tab5 still shows as upcoming. */
    cJSON_AddNumberToObject(root, "now",     (double)(int64_t)time(NULL));

    cJSON *arr = cJSON_AddArrayToObject(root, "events");
    for (int i = 0; i < n && arr; i++) {
        cJSON *o = cJSON_CreateObject();
        if (!o) break;
        cJSON_AddStringToObject(o, "what", ev[i].what);
        /* Omitted when empty, like psk_rx's optional fields: a contest has no
         * reference, and "" would read as one that failed to arrive. */
        if (ev[i].ref[0]) cJSON_AddStringToObject(o, "ref", ev[i].ref);
        cJSON_AddStringToObject(o, "src", ev[i].src);
        /* The column form, computed by the SAME function the pane uses, so the
         * two surfaces cannot name a source differently. */
        cJSON_AddStringToObject(o, "srcs", sched_src_short(ev[i].src));
        /* 0 means the feed gave no usable time - sent as 0 rather than omitted
         * because the pane draws "--:--" for it and the page must do the same. */
        cJSON_AddNumberToObject(o, "start", (double)ev[i].start_unix);
        cJSON_AddNumberToObject(o, "end",   (double)ev[i].end_unix);
        cJSON_AddBoolToObject(o,   "contest", ev[i].is_contest);
        cJSON_AddItemToArray(arr, o);
    }
    heap_caps_free(ev);

    char *txt = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!txt) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t e = httpd_resp_sendstr(req, txt);
    cJSON_free(txt);
    return e;
}

/* GET /api/wspr - the spot list and the cycle state, mirroring /api/decodes'
 * shape so the browser side needs no new idioms.
 *
 * Distance and bearing are computed HERE, from the same util/maidenhead.c the
 * Tab5 list uses, for the reason /api/decodes already gives: one implementation
 * means the two screens cannot disagree, and it picks up the miles setting for
 * free. */
static esp_err_t wspr_handler(httpd_req_t *req)
{
    /* Answer honestly rather than with an empty spot list: "disabled" and
     * "enabled but nothing heard yet" look identical otherwise, and a browser
     * cannot tell which it is looking at. */
    if (!wspr_feature_enabled()) {
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"enabled\":false,\"spots_held\":0,"
                                "\"unique_calls\":0,\"rx_live\":false,"
                                "\"rx_status\":\"WSPR is not enabled\","
                                "\"spots\":[]}");
        return ESP_OK;
    }

    int total = wspr_spots_count();
    int want  = total < 128 ? total : 128;

    wspr_spot_t *snap = NULL;
    int n = 0;
    if (want > 0) {
        /* PSRAM, never the httpd task's stack - same rule as decodes_handler. */
        snap = heap_caps_malloc(sizeof(wspr_spot_t) * want,
                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!snap) return httpd_resp_send_500(req);
        n = wspr_spots_get(snap, want);
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "spots_held",   total);
    cJSON_AddNumberToObject(root, "unique_calls", wspr_spots_unique_calls());
    /* Present only while band hopping is on - the page's Hold / Next buttons. */
    {
        bool held = false, next = false;
        if (wspr_screen_view_hop_state(&held, &next)) {
            cJSON *h = cJSON_AddObjectToObject(root, "hop");
            if (h) {
                cJSON_AddBoolToObject(h, "held", held);
                cJSON_AddBoolToObject(h, "next_pending", next);
            }
        }
    }
    /* The distance unit is the DEVICE's setting, so it travels with the data.
       km is always what the spots carry; this says how to label and convert
       them, so the two screens cannot disagree the way they just did. */
    cJSON_AddBoolToObject(root, "miles", settings_get_distance_in_miles());
    /* The dial IN FORCE, so the browser's band control can follow a band hop.
       It was set once when the list was built and never again, so it went on
       naming the band the operator chose while the radio had moved on (Dirk
       DK7CVD, 2026-09-08). */
    { SETTINGS_ON_HEAP(ws); settings_load_all(ws);
      cJSON_AddNumberToObject(root, "dial_hz", (double)ws->wspr_dial_hz); }
    cJSON_AddBoolToObject  (root, "rx_live",      wspr_rx_running());
    cJSON_AddStringToObject(root, "rx_status",    wspr_rx_status());
    /* The radio's OWN measurement of the last burst, and the PA voltage in
     * force - so an A/B can be read off one endpoint instead of correlated
     * from separate log lines afterwards, which is how a measurement got
     * attributed to the wrong burst on 2026-08-29. */
    { float pw, sw;
      if (wspr_tx_get_last_power_swr(&pw, &sw)) {
          cJSON_AddNumberToObject(root, "last_tx_watts", pw);
          cJSON_AddNumberToObject(root, "last_tx_swr",   sw);
          cJSON_AddNumberToObject(root, "advised_dbm", wspr_tx_advised_dbm());
      } }
    cJSON_AddNumberToObject(root, "pa_voltage_x10", cat_get_pa_voltage_x10());
    /* The web WSPR poll used to fetch the WHOLE /api/settings every 5 s just to
     * read this one flag - and every settings GET queued an RG; to the radio
     * (log audit 2026-09-13). Carried here instead. */
    cJSON_AddBoolToObject(root, "wspr_tx_en", settings_get_wspr_tx_en());

    /* ⭐ THE TRANSMIT STATE, so the browser can show what the Tab5's TX button
     * shows rather than inferring it from rx_status text. Same three states and
     * the same countdown the button uses. */
    {
        char txt[64];
        int secs = 0;
        wspr_tx_state_t tst = wspr_tx_get_status(txt, sizeof(txt), &secs);
        cJSON_AddStringToObject(root, "tx_state",
            tst == WSPR_TX_ACTIVE ? "active" : tst == WSPR_TX_ARMED ? "armed" : "idle");
        cJSON_AddNumberToObject(root, "tx_secs", secs);
    }
    /* Time to the next cycle that will ACTUALLY transmit, which is a different
     * question from tx_secs above (that one counts an armed burst down to its
     * own slot). -1 when nothing is scheduled. See wspr_rx.h. */
    cJSON_AddNumberToObject(root, "next_tx_secs", wspr_rx_seconds_to_next_tx());

    /* ⭐ THE THREE THINGS THE TAB5'S LEFT PANE SHOWS AND THE BROWSER DID NOT.
     * Operator, 2026-09-02: "I still see no: Stations per cycle graphics - Best
     * DX - wsprnet data". Each is served from the SAME accessor the Tab5 reads,
     * never re-derived here, so the two screens cannot drift apart - the rule
     * the KM/BRG/COUNTRY columns already follow.
     *
     * All three are small and change every cycle, so unlike the band list they
     * belong in the ordinary poll rather than behind a query flag. */
    {
        wspr_spot_t dx;
        if (wspr_spots_best_dx(&dx) && dx.km >= 0) {
            cJSON *o = cJSON_AddObjectToObject(root, "best_dx");
            cJSON_AddStringToObject(o, "call", dx.call);
            cJSON_AddStringToObject(o, "grid", dx.grid);
            /* Spelled out, like the spot rows' country column and for the same
             * reason: the browser has the width. Falls back the way the Tab5's
             * own line does when the callsign is not in the DXCC table. */
            {
                const char *full = country_display(dx.call, 64);
                cJSON_AddStringToObject(o, "country",
                    (full && full[0]) ? full : (dx.cty[0] ? dx.cty : dx.grid));
            }
            cJSON_AddNumberToObject(o, "km",  dx.km);
            cJSON_AddNumberToObject(o, "pwr", dx.power_dbm);
        } else {
            /* null, not an empty object - "nothing heard yet" is a state the
             * browser should render as such, not as a row of blanks. */
            cJSON_AddNullToObject(root, "best_dx");
        }
    }

    {
        uint8_t h[WSPR_CYCLE_HISTORY];
        int nh = wspr_rx_cycle_history(h, WSPR_CYCLE_HISTORY);
        /* Oldest first, as the accessor promises. The browser scales to the
         * busiest cycle held rather than to a fixed ceiling - what matters is
         * whether the band is rising or falling, and a fixed scale flattens a
         * quiet band into nothing. Same choice the Tab5's bars make. */
        cJSON *a = cJSON_AddArrayToObject(root, "history");
        for (int i = 0; i < nh; i++) cJSON_AddItemToArray(a, cJSON_CreateNumber(h[i]));
    }

    {
        cJSON *o = cJSON_AddObjectToObject(root, "net");
        /* ⚠ ASK the uploader, never restate a belief about it. The Tab5's own
         * line said "off" as a string literal while the operator watched his
         * spots appear on wsprnet.org. */
        cJSON_AddStringToObject(o, "status", wsprnet_status());
        /* Reports ACCEPTED since boot. A separate number from "calls" below
         * and they will not agree: that one counts callsigns in the current
         * spot table, this one every accepted report, calls
         * long aged out of the table included. Asked for after a 20-hour run
         * where the per-pass count cleared every two minutes. */
        cJSON_AddNumberToObject(o, "sent_total", wsprnet_sent_total());
        /* Calls heard more than once. Until 2026-12-03 this was the wsprnet
         * publication gate; it gates nothing now (wspr_spots.h). Kept as a
         * field because forks read /api/wspr. */
        cJSON_AddNumberToObject(o, "confirmed", wspr_spots_repeat_calls());
        cJSON_AddNumberToObject(o, "calls",     wspr_spots_unique_calls());
    }

    /* The WSPR dial frequencies, sent ONLY when asked for (?bands=1) - the list
     * never changes, so putting it in a poll would spend bytes on this link for
     * ever. Same contract as /api/status?presets=1, and built from the SAME
     * accessor the Tab5's own picker uses (wspr_bands), so the two cannot
     * disagree about what a band is.
     *
     * ⚠ That mattered this week: the FT8/FT4 equivalent went through a second
     * path that had been compiled out, and served the FT8 table as FT4 without
     * anything noticing. One accessor, both screens. */
    {
        char q[96];
        if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK &&
            httpd_query_key_value(q, "bands", (char[4]){0}, 4) == ESP_OK) {
            int nb = 0;
            const wspr_band_t *bl = wspr_bands(&nb);
            cJSON *arr = cJSON_AddArrayToObject(root, "bands");
            for (int i = 0; i < nb; i++) {
                /* Same rule as the FT8 presets above and as the Tab5's
                 * wspr_bands_available() - the radio's list, not ours. */
                if (!cat_radio_has_band(bl[i].name)) continue;
                cJSON *o = cJSON_CreateObject();
                cJSON_AddStringToObject(o, "band",  bl[i].name);
                /* No "label": it was a hardcoded second copy of the dial that
                   no setting could reformat (#302). The browser has hz and
                   fmtHz(), so it punctuates it the same way as everything
                   else on the page. */
                cJSON_AddNumberToObject(o, "hz",    (double)bl[i].dial_hz);
                cJSON_AddItemToArray(arr, o);
            }
        }
    }

    cJSON *arr = cJSON_AddArrayToObject(root, "spots");
    for (int i = 0; i < n; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "call", snap[i].call);
        cJSON_AddStringToObject(o, "grid", snap[i].grid);
        cJSON_AddStringToObject(o, "cty",  snap[i].cty);
        /* Spelled out for the browser, which has the width. The Tab5's own pane
         * keeps the 3-letter form because it genuinely does not - same split the
         * FT8 list already makes. Looked up from the callsign here rather than
         * stored, so the spot struct stays small. */
        {
            const char *full = country_display(snap[i].call, 64);
            cJSON_AddStringToObject(o, "country", full ? full : "");
        }
        /* WHICH BAND THE SPOT CAME FROM. Kevin KQ4DTX, 2026-10-19: "add a
         * column for band heard on in the WSPR section for the web browser.
         * It shows this on the Tab5 but doesn't show it when looking at it
         * over the web browser."
         *
         * Derived HERE from the stored dial with wspr_band_name_for_dial(),
         * the same call the Tab5 column makes, so the two screens cannot name
         * a band differently. The struct deliberately keeps the DIAL and not
         * a label (wspr_spots.h says why), and a spot recorded before the
         * dial was kept has none - that sends "" rather than a guess, which
         * is the same honesty the Tab5 shows. */
        {
            const char *bn = wspr_band_name_for_dial(snap[i].dial_hz);
            cJSON_AddStringToObject(o, "band", bn ? bn : "");
        }
        cJSON_AddNumberToObject(o, "utc",   (double)snap[i].cycle_utc);
        cJSON_AddNumberToObject(o, "hz",    snap[i].freq_hz);
        /* null, not a number, when nothing measured it - the browser renders
         * "--" rather than inventing a value. */
        if (snap[i].snr_db == WSPR_SNR_UNKNOWN) cJSON_AddNullToObject(o, "snr");
        else cJSON_AddNumberToObject(o, "snr", snap[i].snr_db);
        if (snap[i].drift_hz == WSPR_DRIFT_UNKNOWN) cJSON_AddNullToObject(o, "drift");
        else cJSON_AddNumberToObject(o, "drift", snap[i].drift_hz);
        cJSON_AddNumberToObject(o, "pwr",   snap[i].power_dbm);
        cJSON_AddNumberToObject(o, "km",    snap[i].km);
        cJSON_AddNumberToObject(o, "brg",   snap[i].bearing_deg);
        /* DT - where in the cycle the transmission started, seconds. null when
           it was never measured, same rule as snr and drift: a spot from before
           this field existed must not print a fabricated 0.0. */
        if (snap[i].dt_tenths == WSPR_DT_UNKNOWN) cJSON_AddNullToObject(o, "dt");
        else cJSON_AddNumberToObject(o, "dt", snap[i].dt_tenths / 10.0);
        /* The waterfall letter (#360), asked of the device rather than derived
         * in the page: the marks are assigned once, here, so the Tab5 and the
         * browser can never number the same cycle differently. Empty for a spot
         * whose cycle has scrolled off the carpet - there is no trace left for
         * it to point at, and a letter that pointed at the wrong one would be
         * worse than none. */
        {
            char sc[2] = { wspr_rx_mark_for_freq(snap[i].freq_hz,
                                                 snap[i].cycle_utc), 0 };
            cJSON_AddStringToObject(o, "s", sc[0] ? sc : "");
        }
        cJSON_AddItemToArray(arr, o);
    }

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    free(snap);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, out);
    free(out);
    return ESP_OK;
}

static esp_err_t decodes_handler(httpd_req_t *req)
{
    // ~11 KB of rows: PSRAM, never the httpd task's stack.
    ft8_call_t *snap = heap_caps_malloc(sizeof(ft8_call_t) * FT8_CALL_TABLE_SIZE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!snap) return httpd_resp_send_500(req);

    int n = 0;
    /* ALL bands: after a band hop the previous band's rows are kept until they
     * age out, and the browser shows them under a separator like the Tab5.
     * Each row says its band ("band") and whether it is the radio's band now
     * ("ob" = other band). A reply to an "ob" row is refused by the reply path,
     * which reads ft8_screen_get_all() - current band only. */
    ft8_screen_get_all_bands(snap, FT8_CALL_TABLE_SIZE, &n);

    SETTINGS_ON_HEAP(qs);
    settings_load_all(qs);

    char pin[FT8_CALL_MAX_LEN] = {0};
    ft8_qso_get_pinned_call(pin, sizeof(pin));
    char me[FT8_CALL_MAX_LEN] = {0};
    for (size_t i = 0; i < sizeof(me) - 1 && qs->my_callsign[i]; i++)
        me[i] = (char)toupper((unsigned char)qs->my_callsign[i]);

    ft8_screen_sort_rows(snap, n, me, pin);

    // Same hides as the Tab5 list: other stations' CQs during our own CQ run (or
    // whenever "exclude plain CQ" is set), and the include/exclude filter terms.
    // The our-parity hide is deliberately NOT applied here - it exists because a
    // row frozen on screen for minutes is confusing on the Tab5's fixed-height
    // list; the browser shows an age column instead, which answers it honestly.
    bool hide_cq = (ft8_qso_cq_filter_active() && !qs->ft8_filters.cq_show_others)
                   || qs->ft8_filters.excl_plain_cq;

    // Distance/bearing for the browser's own KM|BRG columns (Tony Abbey asked
    // for the distance the Tab5 already shows). Computed HERE, from the same
    // util/maidenhead.c the Tab5 list uses, rather than in JS from the grid: one
    // implementation means the two screens cannot disagree, and it picks up the
    // miles setting for free. Same shape as /api/psk_rx's km/brg fields.
    double my_lat = 0.0, my_lon = 0.0;
    bool have_me_loc = qs->my_grid[0] && maidenhead_to_latlon(qs->my_grid, &my_lat, &my_lon);

    cJSON *root = cJSON_CreateObject();
    if (!root) { heap_caps_free(snap); return httpd_resp_send_500(req); }
    cJSON_AddStringToObject(root, "mode", ft8_op_mode_name());
    // So the browser can label the column MI or KM exactly as the Tab5 does.
    cJSON_AddBoolToObject(root, "miles", qs->distance_in_miles);
    cJSON_AddStringToObject(root, "working", pin);
    /* Same two numbers' inputs as the Tab5: -1 = no period decoded yet. */
    cJSON_AddNumberToObject(root, "last_period", ft8_screen_get_last_period());
    cJSON_AddNumberToObject(root, "max_age", ft8_screen_max_age_sec());
    /* The band timing consensus, so the browser can show the SAME corrected DT
     * the Tab5 shows alongside the raw one.
     *
     * Until now the browser sent only the per-row raw dt and the Tab5 showed
     * dt minus this consensus, both under a column headed "DT". The two
     * therefore disagreed by the whole RX audio latency (~0.5 s) and there was
     * nothing on either screen to say why - reported by Randy N4OPI on
     * 2026-10-08 with a table of the two readings side by side.
     *
     * Sent once per response rather than folded into each row: it is a property
     * of the slot, not of a station, and the browser needs the raw value too. */
    {
        int consensus = 0;
        bool have = ft8_get_last_timing_ms(&consensus);
        cJSON_AddNumberToObject(root, "dt_consensus", have ? consensus : 0);
        /* DISTINCT STATIONS behind that consensus. <2 means the corrected
           column is identically zero and must render "--" - same rule and same
           accessor as the Tab5 list, so the two screens cannot disagree. */
        cJSON_AddNumberToObject(root, "dt_stations", ft8_get_last_timing_stations());
    }
    cJSON *arr = cJSON_AddArrayToObject(root, "rows");

    int64_t now = (int64_t)time(NULL);
    int slot_ms = ft8_op_mode_slot_ms();
    // The station we are working is never hidden by a display filter (#176, Roy
    // KI0ER) - same rule and same accessor as the Tab5's rebuild_list(), so the
    // two screens cannot disagree about who is worth showing.
    char working[16] = {0};
    ft8_qso_get_working_target(working, sizeof(working));
    // Hoisted: the worked-before test is band-scoped, and the band comes from the
    // dial - not from r->last_freq, which is the station's AUDIO tone.
    const uint32_t cur_dial_hz = cat_get_frequency();
    // Roster (#25): one bounded catch-up per request, then the per-row tag -
    // the same award_roster_tag() the Tab5 list colours and hides by.
    award_tick(2000);
    const bool roster_band = qs->ft8_filters.roster_band_mode != 0;
    const roster_filter_t rf = {
        .only_wanted = qs->ft8_filters.roster_only_wanted,
        .wanted      = qs->ft8_filters.roster_wanted,
        .band_mode   = roster_band,
        .new_calls   = qs->ft8_filters.roster_new_calls,
        .lotw_only   = qs->ft8_filters.roster_lotw_only,
        .sub_groups  = qs->ft8_filters.roster_sub_groups,
    };
    const bool js8_list = ft8_op_mode_get() == FT8_OP_MODE_JS8;
    /* Two passes over the sorted rows: the current band first, then every
     * other band - the order the separator needs. */
    for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < n; i++) {
        const ft8_call_t *r = &snap[i];
        const bool on_cur = ft8_screen_row_on_current_band(r);
        if (on_cur != (pass == 0)) continue;
        /* The band the row was HEARD on, for worked-before. */
        const uint32_t dial_hz = r->dial_hz ? r->dial_hz : cur_dial_hz;
        bool is_partner = working[0] && strcasecmp(r->call, working) == 0;
        /* And anyone talking to US - the same exemption the Tab5 list makes,
         * swept here at the same time because the two lists filter separately
         * and this is the second place #176's rule stopped short. Serhiy
         * AA1SL could not see the stations answering his CQ with only_cq set.
         * `me` is already upper-cased above for the sort. */
        const bool mentions_me = me[0] && strstr(r->last_text, me);
        const roster_tag_t aw = award_roster_tag(r->call, dial_hz, roster_band);
        if (!is_partner && !mentions_me) {
            if (hide_cq && strncmp(r->last_text, "CQ ", 3) == 0) continue;
            // Worked before on this band, and the operator asked for them to go
            // (Randy N4OPI). Applied HERE as well as on the Tab5 because the two
            // lists filter separately - the defect js8_chat_copy() records, one
            // screen filtering and the other not.
            if (qs->ft8_filters.hide_worked_before &&
                adif_log_contains_call_on_band(r->call, dial_hz)) continue;
            // Roster hunting filters: NOT in JS8, same exemption and reason as
            // the Tab5 list (ft8_screen_view.c, operator 2026-12-06).
            if (!js8_list && !award_roster_shown(r->call, r->last_grid, dial_hz, &rf)) continue;
            if (!js8_list && qs->ft8_filters.incl_cq_only &&
                !award_roster_calling(r->last_text, qs->ft8_filters.roster_rr73_cq)) continue;
            if (!ft8_filter_match(r->last_text, &qs->ft8_filters)) continue;
        }

        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "call", r->call);
        cJSON_AddStringToObject(o, "text", r->last_text);
        cJSON_AddStringToObject(o, "grid", r->last_grid);
        // The country - the one thing in this row you cannot read off the
        // message text, and it was missing from the browser list entirely
        // (that column carried GRID, which the message already repeats).
        //
        // SPELLED OUT here, unlike the Tab5. Both screens ask the same
        // dxcc_lookup* over the same callsign so they can never disagree about
        // WHO a station is, but the Tab5 has a 52 px column and must abbreviate
        // to three letters; a browser window has room for "Czech Republic", and
        // a name you can read beats a code you have to decode.
        {
            const char *cty = country_display(r->call, 64);
            if (cty && cty[0]) cJSON_AddStringToObject(o, "cty", cty);
        }
        cJSON_AddNumberToObject(o, "snr",  r->last_snr_db);
        cJSON_AddNumberToObject(o, "hz",   r->last_freq);
        cJSON_AddNumberToObject(o, "dt",   r->last_dt_ms);
        cJSON_AddNumberToObject(o, "age",  (double)(now - r->last_utc));
        cJSON_AddNumberToObject(o, "heard", r->heard_count);
        // km/brg omitted entirely when either grid is missing - the browser then
        // shows "--", the same as the Tab5. Never send a distance we cannot
        // stand behind (see the ADIF "never fabricate a value" rule).
        double rlat = 0.0, rlon = 0.0;
        if (have_me_loc && r->last_grid[0]
            && maidenhead_to_latlon(r->last_grid, &rlat, &rlon)) {
            double km = haversine_km(my_lat, my_lon, rlat, rlon);
            cJSON_AddNumberToObject(o, "km",
                (int)((qs->distance_in_miles ? km * 0.621371 : km) + 0.5));
            cJSON_AddNumberToObject(o, "brg",
                (int)(bearing_deg(my_lat, my_lon, rlat, rlon) + 0.5));
        }
        // Which 15 s (or 7.5 s) window it was heard in - the E/O column.
        if (slot_ms > 0) {
            int64_t sidx = (r->last_utc * 1000 + slot_ms / 2) / slot_ms;
            cJSON_AddStringToObject(o, "sl", (sidx % 2) == 0 ? "E" : "O");
        }
        cJSON_AddBoolToObject(o, "me",  me[0] && strstr(r->last_text, me) != NULL);
        cJSON_AddBoolToObject(o, "cq",  strncmp(r->last_text, "CQ ", 3) == 0);
        // Worked before ON THIS BAND (Randy N4OPI: "it would be nice if the FT8
        // decode list had some colour coding, especially for worked stations").
        // Band-scoped, not any-band, because the same station on a new band is a
        // new band-slot and worth working - the same rule the auto-answer
        // worked-before filter uses, so the browser cannot disagree with it.
        cJSON_AddBoolToObject(o, "wk",  dial_hz ? adif_log_contains_call_on_band(r->call, dial_hz) : false);
        // Roster tag for the COUNTRY cell: new / band / wkd / cfm. Omitted
        // when unknown, and for a row from the band before a hop (the Tab5
        // draws those plain too).
        if (on_cur && aw != ROSTER_UNKNOWN)
            cJSON_AddStringToObject(o, "aw", award_roster_tag_name(aw));
        /* State marker (#25 item 1), as on the Tab5: "st" the code, "as" its
         * tag, only while the group is chased and the State is known. */
        if (on_cur && rf.sub_groups) {
            int sub = -1;
            const roster_tag_t as = award_roster_sub_tag(r->call, r->last_grid, dial_hz,
                                                         roster_band, rf.sub_groups, &sub);
            if (as != ROSTER_UNKNOWN && sub >= 0) {
                cJSON_AddStringToObject(o, "st", subdiv_code(sub));
                cJSON_AddStringToObject(o, "as", award_roster_tag_name(as));
            }
        }
        {   // LoTW upload within 183 days; absent while the list is not loaded
            const lotw_act_t lw = lotw_act_recent(r->call);
            if (lw != LOTW_ACT_UNKNOWN) cJSON_AddBoolToObject(o, "lw", lw == LOTW_ACT_YES);
        }
        cJSON_AddBoolToObject(o, "pin", pin[0] && strcmp(r->call, pin) == 0);
        {
            const char *bn = adif_log_band_for_freq(dial_hz);
            if (bn[0]) cJSON_AddStringToObject(o, "band", bn);
            if (!on_cur) cJSON_AddBoolToObject(o, "ob", true);
        }
        cJSON_AddItemToArray(arr, o);
    }
    heap_caps_free(snap);

    // The pileup: stations calling US while we are busy. Small (12 max) and
    // exactly what a remote operator wants to see between exchanges.
    {
        ft8_pileup_entry_t pe[FT8_PILEUP_MAX];
        int np = ft8_pileup_get_all(pe, FT8_PILEUP_MAX);
        cJSON *parr = cJSON_AddArrayToObject(root, "pileup");
        for (int i = 0; i < np; i++) {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "call", pe[i].call);
            cJSON_AddNumberToObject(o, "snr",  pe[i].snr_db);
            cJSON_AddNumberToObject(o, "hz",   pe[i].freq_hz);
            cJSON_AddNumberToObject(o, "age",  (double)(now - pe[i].last_seen_utc));
            cJSON_AddItemToArray(parr, o);
        }
    }

    // The grey-list: who the auto pickers are skipping. The toggle was already
    // in the web settings with no way to see WHO - "why is it ignoring that
    // station?" was undiagnosable from another room.
    {
        char gl[24][12];
        int ng = ft8_greylist_get_all(gl, 24);
        cJSON *garr = cJSON_AddArrayToObject(root, "greylist");
        for (int i = 0; i < ng; i++)
            cJSON_AddItemToArray(garr, cJSON_CreateString(gl[i]));

        /* ⭐ The stations the OPERATOR skipped, separately from the ones the
         * software set aside after timeouts. Randy N4OPI asked to see his own
         * skips and be able to clear them; showing him entries he never made,
         * under a Clear button that also undoes them, would be a different
         * feature wearing the same label. Newest first. */
        char sk[24][12];
        int ns = ft8_greylist_get_skipped(sk, 24);
        cJSON *sarr = cJSON_AddArrayToObject(root, "skipped");
        for (int i = 0; i < ns; i++)
            cJSON_AddItemToArray(sarr, cJSON_CreateString(sk[i]));
    }

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return err;
}

// GET /api/help - the guidance panel's rows, ranked by the device itself.
//
// Deliberately reuses help_triage_collect() and help_topic_get() rather than
// restating any of it in JavaScript: ui/help_topics.c is the ONE place that
// knows which chapter covers what, and the build fails if a page or heading it
// points at has gone (tools/pack_manual.py). A second copy in the web page could
// not be checked that way and would rot silently - which is the exact failure
// the table exists to prevent.
//
// The ranking reflects the TAB5's live state and current screen, which is the
// honest thing for a remote operator: the rows describe what their radio is
// doing, not what their browser is doing.
static esp_err_t help_handler(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);

    // What the Tab5 would open if its own User Manual button were tapped now.
    const help_entry_t *ctx = help_topic_get(help_topic_for_current_context());
    if (ctx) {
        cJSON *c = cJSON_AddObjectToObject(root, "context");
        cJSON_AddStringToObject(c, "page",   ctx->page);
        cJSON_AddStringToObject(c, "anchor", ctx->anchor);
        cJSON_AddStringToObject(c, "label",  ctx->label);
    }

    help_triage_row_t rows[HELP_TRIAGE_MAX];
    int n = help_triage_collect(rows, HELP_TRIAGE_MAX);
    cJSON *arr = cJSON_AddArrayToObject(root, "rows");
    for (int i = 0; i < n; i++) {
        const help_entry_t *e = help_topic_get(rows[i].topic);
        if (!e) continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "symptom", rows[i].symptom);
        cJSON_AddBoolToObject  (o, "flagged", rows[i].flagged);
        cJSON_AddStringToObject(o, "page",    e->page);
        cJSON_AddStringToObject(o, "anchor",  e->anchor);
        cJSON_AddStringToObject(o, "label",   e->label);
        cJSON_AddItemToArray(arr, o);
    }

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    cJSON_free(out);
    return err;
}

// GET /api/manual?page=guide/ft8-tx.md - one page of the built-in manual, as the
// raw markdown that built the site. "toc.json" is a valid page name, so the
// contents list comes from the same endpoint.
//
// Served from the firmware blob (net/manual_embed.c), so the browser gets help
// with NO internet: a POTA operator on a phone hotspot, or a LAN with no route
// out, still gets the whole manual - and it always matches the running firmware,
// which a link to tab5.lav.dk could not promise.
//
// The blob is memory-mapped rodata: no copy, no allocation, and the send is
// bounded by the page size (the largest is ~30 KB).
static esp_err_t manual_handler(httpd_req_t *req)
{
    char q[128] = {0};
    char raw[96] = {0};
    char page[96] = {0};
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK)
        httpd_query_key_value(q, "page", raw, sizeof(raw));
    if (!raw[0]) snprintf(raw, sizeof(raw), "index.md");

    // URL-DECODE, or every page in a subdirectory 404s. httpd_query_key_value
    // hands back the value still percent-encoded, and the browser sends
    // encodeURIComponent("guide/panadapter.md") = "guide%2Fpanadapter.md", which
    // matches nothing in the blob's table of literal paths. That was 15 of the
    // manual's 19 pages unreachable from the web UI - everything except the four
    // at the top level. It read as "HTTP 404" in the reader and looked like a
    // missing page rather than a missing decode.
    {
        size_t o = 0;
        for (size_t i = 0; raw[i] && o + 1 < sizeof(page); i++) {
            if (raw[i] == '%' && isxdigit((unsigned char)raw[i+1]) &&
                                 isxdigit((unsigned char)raw[i+2])) {
                char hex[3] = { raw[i+1], raw[i+2], 0 };
                page[o++] = (char)strtol(hex, NULL, 16);
                i += 2;
            } else if (raw[i] == '+') {
                page[o++] = ' ';
            } else {
                page[o++] = raw[i];
            }
        }
        page[o] = '\0';
    }

    // The blob is a fixed table of known paths, so a lookup miss is the whole
    // guard - there is no filesystem to escape into. Still refuse "..", so a
    // crafted URL never even reaches the lookup looking like a traversal.
    if (strstr(page, "..")) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad page");
        return ESP_FAIL;
    }

    char *data = NULL;
    size_t len = 0;
    if (!manual_embed_get(page, &data, &len) || !data) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such page in the built-in manual");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, strstr(page, ".json") ? "application/json"
                                                   : "text/markdown; charset=utf-8");
    // The manual only changes when the firmware does, so let the browser keep it.
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=3600");
    esp_err_t mrc = httpd_resp_send(req, data, len);
    manual_embed_free(data);
    return mrc;
}

// ---------------------------------------------------------------------------
// GET /rxaudio - live AGC/clip tuning page for rx_audio.c. Dev tool, added
// 2026-09-04 so the operator can drag these themselves while listening,
// instead of relaying "try X" over chat for a reflash each time - every
// slider POSTs straight to /api/cmd's "rxaudio" action (see there for the
// field list) and takes effect on the very next audio sample, no restart.
// Same self-contained-page pattern as filebrowser.c's PAGE: single-quoted
// HTML attrs + backtick JS template literals, so the outer C string needs no
// escaping. Not linked from the main UI - reached directly by URL.
static const char RXAUDIO_TUNE_PAGE[] =
"<!doctype html><html><head><meta charset='utf-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>RX audio tuning</title><style>"
"body{font-family:system-ui,Segoe UI,Roboto,sans-serif;margin:0;background:#111;color:#eee;padding:16px}"
"h1{font-size:19px;margin:0 0 14px}"
"label{display:block;margin:16px 0 4px;font-size:14px;color:#ccc}"
".row{display:flex;align-items:center;gap:10px}"
"input[type=range]{flex:1}"
".val{min-width:74px;text-align:right;color:#7bf;font-variant-numeric:tabular-nums}"
"#clips{font-size:28px;margin:20px 0;color:#f66}"
"#clips.clean{color:#7c7}"
"#note{color:#999;font-size:13px}"
"button{background:#2a6;color:#fff;border:0;padding:9px 15px;border-radius:6px;cursor:pointer;font-size:14px}"
"</style></head><body>"
"<h1>RX audio tuning (live, no reflash)</h1>"
"<div id='clips' class='clean'>clips/s: -</div>"
"<div id='diag' style='font-size:13px;color:#999;margin-bottom:14px'>frame: - / - us (budget 21333)  |  ring timeouts/s: -</div>"
"<button id='reset'>Reset to defaults</button>"
"<div id='sliders'></div>"
"<p id='note'>Drag a slider - it applies immediately. Values reset to firmware"
" defaults on the next reboot (nothing here is persisted) - or tap Reset above"
" any time without waiting for a reboot.</p>"
"<script>"
// def: the value rx_audio.c actually boots with (its DEF_* constants) - the
// tick mark below each slider AND what Reset restores. Sliders alone gave no
// way to tell "off" from "default" (found 2026-09-04: a slider dragged low
// looked identical to a working one, and it silently muted the audio).
"var FIELDS=["
"{k:'agc_gain_max',label:'AGC gain ceiling',min:1,max:400,step:1,def:200},"
"{k:'agc_target',label:'AGC target level',min:500,max:32767,step:100,def:30000},"
"{k:'agc_attack',label:'AGC attack',min:0.0005,max:0.1,step:0.0005,def:0.007},"
"{k:'agc_release',label:'AGC release',min:0.00002,max:0.005,step:0.00002,def:0.00014},"
"{k:'out_clamp',label:'Output clamp (clip point)',min:1000,max:32767,step:100,def:32000}"
"];"
"var box=document.getElementById('sliders');"
"function apply(f,val){"
"var body={};body[f.k]=val;"
"return fetch('/api/cmd',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(Object.assign({action:'rxaudio'},body))});"
"}"
"FIELDS.forEach(f=>{"
"var l=document.createElement('label');l.textContent=f.label+' (default '+f.def+')';box.appendChild(l);"
"var row=document.createElement('div');row.className='row';"
"var s=document.createElement('input');s.type='range';s.min=f.min;s.max=f.max;s.step=f.step;s.id='s_'+f.k;"
"var v=document.createElement('span');v.className='val';v.id='v_'+f.k;"
"row.appendChild(s);row.appendChild(v);box.appendChild(row);"
"s.oninput=()=>{v.textContent=s.value;apply(f,parseFloat(s.value));};"
"});"
"document.getElementById('reset').onclick=()=>{"
"FIELDS.forEach(f=>{apply(f,f.def);var s=document.getElementById('s_'+f.k),v=document.getElementById('v_'+f.k);s.value=f.def;v.textContent=f.def;});"
"};"
"function poll(){fetch('/api/cmd',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({action:'rxaudio'})})"
".then(r=>r.json()).then(d=>{"
"FIELDS.forEach(f=>{var s=document.getElementById('s_'+f.k),v=document.getElementById('v_'+f.k);"
"if(document.activeElement!==s){s.value=d[f.k];v.textContent=d[f.k];}});"
"var c=document.getElementById('clips');var rate=d.clips_since_last_read;"
"c.textContent='clips/s: '+rate;c.className=rate>0?'':'clean';"
"document.getElementById('diag').innerHTML="
"'frame: '+d.frame_us_avg+' / '+d.frame_us_max+' us (budget 21333)'"
"+'  |  ring timeouts/s: '+d.read_timeouts+' ('+d.frame_count+' frames/s)'"
"+'<br>read: '+d.read_us_avg+' / '+d.read_us_max+' us  |  write: '+d.write_us_avg+' / '+d.write_us_max+' us';"
"}).catch(()=>{});}"
"poll();setInterval(poll,1000);"
"</script></body></html>";

static esp_err_t rxaudio_tune_page_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, RXAUDIO_TUNE_PAGE, HTTPD_RESP_USE_STRLEN);
}

static const httpd_uri_t uri_rxaudio_tune = {
    .uri = "/rxaudio", .method = HTTP_GET, .handler = rxaudio_tune_page_handler,
};

// once-per-second /api/status that undersamples dynamic signals and reads low.
// Same dsp call + params as status_handler and render.c's Tab5 S-meter, so the
// dBm value is identical — only the polling cadence differs.
static esp_err_t signal_handler(httpd_req_t *req)
{
    float peak_dbm = -999.0f;
    int vfo_bin = ((ui_get_if_bin_shift(DSP_FFT_SIZE) % DSP_FFT_SIZE) + DSP_FFT_SIZE) % DSP_FFT_SIZE;
    char buf[32];
    if (dsp_get_peak_dbm_around_vfo(vfo_bin, 64, &peak_dbm) == ESP_OK)
        snprintf(buf, sizeof(buf), "{\"dbm\":%.1f}", (double)peak_dbm);
    else
        snprintf(buf, sizeof(buf), "{\"dbm\":null}");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
}

static const httpd_uri_t uri_signal = {
    .uri = "/api/signal", .method = HTTP_GET, .handler = signal_handler,
};

// ---------------------------------------------------------------------------
// GET/POST /api/drawer_map - the Tab5's Basic/Advanced menu membership.
//
// Reached only from the web UI's "Tab5 config" button, next to Save in the
// Settings window (operator, 2026-08-28): "This way it is not prominent - but
// those nerds like me Sam and Don can play with it". Deliberately NOT a control
// on the Tab5 itself - it is a setup decision, made once, not something to meet
// while operating.
//
// The rows come from the SAME table the drawer lays itself out from, in drawer
// order, so the page cannot show a section the firmware does not have, cannot
// miss one, and cannot invent an order of its own.
static esp_err_t drawer_map_get_handler(httpd_req_t *req)
{
    cJSON *root  = cJSON_CreateObject();
    cJSON *items = cJSON_AddArrayToObject(root, "items");
    int n = ui_drawer_map_count();
    for (int i = 0; i < n; i++) {
        int id = 0; const char *grp = NULL; const char *lbl = NULL;
        bool b = false, a = false;
        if (!ui_drawer_map_entry(i, &id, &grp, &lbl, &b, &a)) continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "id",    id);
        cJSON_AddStringToObject(o, "group", grp ? grp : "");
        cJSON_AddStringToObject(o, "label", lbl ? lbl : "");
        cJSON_AddBoolToObject  (o, "basic", b);
        cJSON_AddBoolToObject  (o, "adv",   a);
        cJSON_AddItemToArray(items, o);
    }
    char *txt = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_sendstr(req, txt ? txt : "{}");
    if (txt) free(txt);
    return r;
}

static esp_err_t drawer_map_post_handler(httpd_req_t *req)
{
    // Body is a list of {id, basic, adv}. Sized from content_len with a receive
    // LOOP, never a fixed buffer and a single recv: CLAUDE.md records exactly
    // that shape silently truncating a settings POST once one checkbox too many
    // was added, and every save then failing with an unexplained 400.
    int total = req->content_len;
    if (total <= 0 || total > 8192) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"bad length\"}");
    }
    char *buf = malloc(total + 1);
    if (!buf) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"no memory\"}");
    }
    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, buf + got, total - got);
        if (r <= 0) { free(buf); return ESP_FAIL; }
        got += r;
    }
    buf[got] = 0;

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    // ⛔ "Restore defaults" is checked BEFORE the items[] validation, because the
    // first version put it after and it was therefore unreachable - the button
    // answered {"ok":false,"error":"expected items[]"} every time.
    cJSON *jdef = root ? cJSON_GetObjectItem(root, "defaults") : NULL;
    if (jdef && cJSON_IsTrue(jdef)) {
        cJSON_Delete(root);
        ui_drawer_map_defaults();
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":true,\"note\":\"defaults restored\"}");
    }

    cJSON *items = root ? cJSON_GetObjectItem(root, "items") : NULL;
    if (!cJSON_IsArray(items)) {
        if (root) cJSON_Delete(root);
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"expected items[]\"}");
    }

    // ⛔ Start from the CURRENT masks, so an id the caller did not mention is
    // left alone. The first version started from zero, which is fine for the web
    // page (it always sends every row) and a trap for anyone driving this by
    // hand - posting a single item hid the entire drawer but one section, which
    // is exactly what happened the first time it was tested. This endpoint is
    // aimed at people who will curl it, so it has to survive being curled.
    uint64_t basic = 0, adv = 0;
    ui_drawer_map_masks(&basic, &adv);
    cJSON *it = NULL;
    cJSON_ArrayForEach(it, items) {
        cJSON *jid = cJSON_GetObjectItem(it, "id");
        if (!cJSON_IsNumber(jid)) continue;
        int id = jid->valueint;
        if (id < 0 || id > 63) continue;            // bit index must be in range
        cJSON *jb = cJSON_GetObjectItem(it, "basic");
        cJSON *ja = cJSON_GetObjectItem(it, "adv");
        // Set OR clear per mentioned id; absent keys leave that bit as it was.
        if (jb) { if (cJSON_IsTrue(jb)) basic |= 1ULL << id; else basic &= ~(1ULL << id); }
        if (ja) { if (cJSON_IsTrue(ja)) adv   |= 1ULL << id; else adv   &= ~(1ULL << id); }
    }
    cJSON_Delete(root);

    ui_drawer_map_set(basic, adv);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static const httpd_uri_t uri_drawer_map_get = {
    .uri = "/api/drawer_map", .method = HTTP_GET, .handler = drawer_map_get_handler,
};
static const httpd_uri_t uri_drawer_map_post = {
    .uri = "/api/drawer_map", .method = HTTP_POST, .handler = drawer_map_post_handler,
};

static const httpd_uri_t uri_wf_get = {
    .uri = "/api/wf", .method = HTTP_GET, .handler = wf_get_handler,
};

static const httpd_uri_t uri_tone_get = {
    .uri = "/api/tone", .method = HTTP_GET, .handler = tone_get_handler,
};

static const httpd_uri_t uri_tone_post = {
    .uri = "/api/tone", .method = HTTP_POST, .handler = tone_post_handler,
};

static const httpd_uri_t uri_memory_get = {
    .uri = "/api/memory", .method = HTTP_GET, .handler = memory_get_handler,
};

static const httpd_uri_t uri_memory_post = {
    .uri = "/api/memory", .method = HTTP_POST, .handler = memory_post_handler,
};

// GET  /api/shortcuts -> { actions:[...], bindings:[{mods,key,action}], max }
// POST /api/shortcuts <- { bindings:[...] }  or  { reset:true }
//
// The action LIST is served with the bindings rather than hardcoded in the
// page, so the editor can never offer an action this firmware does not have or
// miss one it gained. The page shows names; the wire carries ids.
static esp_err_t shortcuts_get_handler(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_500(req);

    cJSON *acts = cJSON_AddArrayToObject(root, "actions");
    for (int i = 0; acts && i < ui_kbd_action_count(); i++)
        cJSON_AddItemToArray(acts, cJSON_CreateString(ui_kbd_action_name(i)));

    kbd_binding_t b[KBD_BINDINGS_MAX];
    int n = ui_kbd_bindings_get(b, KBD_BINDINGS_MAX);
    cJSON *arr = cJSON_AddArrayToObject(root, "bindings");
    for (int i = 0; arr && i < n; i++) {
        cJSON *o = cJSON_CreateObject();
        if (!o) break;
        char key[2] = { b[i].key, 0 };
        cJSON_AddNumberToObject(o, "mods", b[i].mods);
        cJSON_AddStringToObject(o, "key",  key);
        cJSON_AddNumberToObject(o, "action", b[i].action);
        cJSON_AddItemToArray(arr, o);
    }
    cJSON_AddNumberToObject(root, "max", KBD_BINDINGS_MAX);
    // The two modifiers this keyboard can actually produce - measured, not
    // assumed. Sent so the editor's dropdown cannot offer Shift or Fn, which
    // do not exist on it.
    cJSON_AddNumberToObject(root, "mod_ctrl", 0x01);
    cJSON_AddNumberToObject(root, "mod_alt",  0x04);

    char *txt = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!txt) return httpd_resp_send_500(req);
    httpd_resp_set_type(req, "application/json");
    esp_err_t e = httpd_resp_sendstr(req, txt);
    free(txt);
    return e;
}

static esp_err_t shortcuts_post_handler(httpd_req_t *req)
{
    // Sized from content_len with a loop - a fixed buffer and a single recv is
    // the bug that made every settings save fail once the form grew past 1 KB.
    int len = req->content_len;
    if (len <= 0 || len > 8192) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad length");
    char *body = malloc((size_t)len + 1);
    if (!body) return httpd_resp_send_500(req);
    int got = 0;
    while (got < len) {
        int r = httpd_req_recv(req, body + got, len - got);
        if (r <= 0) { free(body); return httpd_resp_send_500(req); }
        got += r;
    }
    body[got] = '\0';

    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");

    if (cJSON_IsTrue(cJSON_GetObjectItem(root, "reset"))) {
        ui_kbd_bindings_reset_defaults();
        cJSON_Delete(root);
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":true,\"reset\":true}");
    }

    cJSON *arr = cJSON_GetObjectItem(root, "bindings");
    if (!cJSON_IsArray(arr)) {
        cJSON_Delete(root);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no bindings array");
    }
    kbd_binding_t b[KBD_BINDINGS_MAX];
    int n = 0;
    cJSON *it = NULL;
    cJSON_ArrayForEach(it, arr) {
        if (n >= KBD_BINDINGS_MAX) break;
        const char *k = cJSON_GetStringValue(cJSON_GetObjectItem(it, "key"));
        cJSON *m = cJSON_GetObjectItem(it, "mods");
        cJSON *a = cJSON_GetObjectItem(it, "action");
        if (!k || !k[0] || !cJSON_IsNumber(m) || !cJSON_IsNumber(a)) continue;
        b[n].mods   = (uint8_t)m->valueint;
        b[n].key    = k[0];
        b[n].action = (uint8_t)a->valueint;
        n++;
    }
    cJSON_Delete(root);
    // ui_kbd_bindings_set() does the real validation (known action, a modifier
    // this keyboard has, a non-empty key) and persists - one place, so the API
    // and any future on-device editor cannot disagree about what is legal.
    ui_kbd_bindings_set(b, n);

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static const httpd_uri_t uri_shortcuts_get = {
    .uri = "/api/shortcuts", .method = HTTP_GET, .handler = shortcuts_get_handler,
};
static const httpd_uri_t uri_shortcuts_post = {
    .uri = "/api/shortcuts", .method = HTTP_POST, .handler = shortcuts_post_handler,
};

static const httpd_uri_t uri_settings_get = {
    .uri = "/api/settings", .method = HTTP_GET, .handler = settings_get_handler,
};

static const httpd_uri_t uri_settings_post = {
    .uri = "/api/settings", .method = HTTP_POST, .handler = settings_post_handler,
};

static const httpd_uri_t uri_wspr = {
    .uri = "/api/wspr", .method = HTTP_GET, .handler = wspr_handler,
};

static const httpd_uri_t uri_decodes = {
    .uri = "/api/decodes", .method = HTTP_GET, .handler = decodes_handler,
};

static const httpd_uri_t uri_psk_rx = {
    .uri = "/api/psk_rx", .method = HTTP_GET, .handler = psk_rx_handler,
};

static const httpd_uri_t uri_sched = {
    .uri = "/api/sched", .method = HTTP_GET, .handler = sched_handler,
};

static const httpd_uri_t uri_help = {
    .uri = "/api/help", .method = HTTP_GET, .handler = help_handler,
};

static const httpd_uri_t uri_manual = {
    .uri = "/api/manual", .method = HTTP_GET, .handler = manual_handler,
};

// ---- QMX terminal (#147) -------------------------------------------------
//
// GET /api/term  -> {"open":bool,"seq":n,"rows":[24 strings],
//                    "rev":[[row,col,len],..],"col":[[row,col,len,fg],..]}
//
// The reverse-video runs are NOT decoration: reverse video is the only thing
// marking the SELECTED menu item, so a client that drops it leaves the operator
// unable to see where they are in the radio's menu. They are sent as runs
// because there are normally one or two per screen - a full 80x24 attribute
// grid would triple the payload for the same information.
static void term_json_row(cJSON *arr, const ansi_term_t *t, int r)
{
    char line[ANSI_COLS + 1];
    ansi_term_row_text(t, r, line);
    int e = ANSI_COLS;
    while (e > 0 && line[e - 1] == ' ') e--;   // trailing blanks carry nothing
    line[e] = '\0';
    cJSON_AddItemToArray(arr, cJSON_CreateString(line));
}

static esp_err_t term_get_handler(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) { httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "oom"); return ESP_FAIL; }

    const ansi_term_t *t = qmx_term_lock_screen();
    if (!t) {
        cJSON_AddBoolToObject(root, "open", false);
    } else {
        cJSON_AddBoolToObject(root, "open", true);
        cJSON_AddNumberToObject(root, "seq", (double)t->dirty_seq);
        cJSON_AddNumberToObject(root, "cursor", t->cursor_visible ? 1 : 0);
        /* Cursor POSITION, not just visibility. Added 2026-08-17 after I claimed
         * "the left arrow does nothing" in a text field having only checked the
         * visibility flag - which cannot show movement. Whether a key moves the
         * cursor is exactly the question when working out how the radio expects a
         * field to be edited, so the position has to be observable. */
        cJSON_AddNumberToObject(root, "cur_row", t->cur_r);
        cJSON_AddNumberToObject(root, "cur_col", t->cur_c);

        cJSON *rows = cJSON_AddArrayToObject(root, "rows");
        cJSON *rev  = cJSON_AddArrayToObject(root, "rev");
        cJSON *col  = cJSON_AddArrayToObject(root, "col");
        for (int r = 0; r < ANSI_ROWS; r++) {
            if (rows) term_json_row(rows, t, r);
            // Collapse each attribute into runs as we walk the row.
            for (int c = 0; c < ANSI_COLS; ) {
                if (t->cell[r][c].reverse) {
                    int s = c;
                    while (c < ANSI_COLS && t->cell[r][c].reverse) c++;
                    if (rev) {
                        cJSON *run = cJSON_CreateArray();
                        cJSON_AddItemToArray(run, cJSON_CreateNumber(r));
                        cJSON_AddItemToArray(run, cJSON_CreateNumber(s));
                        cJSON_AddItemToArray(run, cJSON_CreateNumber(c - s));
                        cJSON_AddItemToArray(rev, run);
                    }
                } else c++;
            }
            for (int c = 0; c < ANSI_COLS; ) {
                uint8_t fg = t->cell[r][c].fg;
                if (fg) {
                    int s = c;
                    while (c < ANSI_COLS && t->cell[r][c].fg == fg) c++;
                    if (col) {
                        cJSON *run = cJSON_CreateArray();
                        cJSON_AddItemToArray(run, cJSON_CreateNumber(r));
                        cJSON_AddItemToArray(run, cJSON_CreateNumber(s));
                        cJSON_AddItemToArray(run, cJSON_CreateNumber(c - s));
                        cJSON_AddItemToArray(run, cJSON_CreateNumber(fg));
                        cJSON_AddItemToArray(col, run);
                    }
                } else c++;
            }
        }
        // #215: SGR parameters the parser does not implement. Every byte ever
        // captured from the MENU screens uses only 0/7/27/33/37, but the
        // Diagnostics screen evidently sends more (Samuel W7STF: it "uses red",
        // and the green Press / <<< >>> labels never appear). Reporting the
        // offenders turns "the colour is wrong" into a list of numbers, so the
        // fix can be measured rather than guessed - ask the operator to open
        // Diagnostics and read this back.
        if (t->unk_n > 0) {
            cJSON *unk = cJSON_AddArrayToObject(root, "unk");
            for (int i = 0; i < t->unk_n; i++) {
                cJSON_AddItemToArray(unk, cJSON_CreateNumber(t->unk[i]));
            }
            cJSON_AddNumberToObject(root, "unk_n", t->unk_count);
        }
        qmx_term_unlock_screen();
    }

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!out) { httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "oom"); return ESP_FAIL; }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t e = httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
    free(out);
    return e;
}

// POST /api/term  {"action":"open"|"close"|"key"|"text", "key":"down", "text":"12"}
static esp_err_t term_post_handler(httpd_req_t *req)
{
    char buf[256];
    int len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (len <= 0) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no body"); return ESP_FAIL; }
    buf[len] = '\0';
    cJSON *root = cJSON_Parse(buf);
    if (!root) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json"); return ESP_FAIL; }

    const cJSON *ja = cJSON_GetObjectItem(root, "action");
    const char *action = cJSON_IsString(ja) ? ja->valuestring : "";
    bool ok = false;
    const char *err = NULL;
    /* T65: a key the transmit guard refused comes back with its reason here,
     * and `err` points at it rather than at "no session". */
    char term_err[128] = {0};

    if (!strcmp(action, "open")) {
        ok = qmx_term_open();
        /* The CAT link-up sets "USB serial ports" to 2 by itself; the radio
         * offers the port only after a power cycle (measured 2026-12-06). */
        if (!ok) err = cat_qmx_usb_serial_ports() == 2
            ? "The radio is set to 2 USB serial ports, but it offers the second "
              "port only after a restart. Power-cycle the QMX once."
            : "The radio did not offer a second serial port. Set "
              "System config > GPS & Ser. ports > USB serial ports to 2, "
              "then power-cycle the QMX.";
    } else if (!strcmp(action, "close")) {
        qmx_term_close();
        ok = true;
    } else if (!strcmp(action, "key")) {
        /* ⛔ T65: a refused key is NOT "no session". Saying so would send the
         * operator power-cycling the radio over a guard doing its job. */
        /* T206: the terminal door refuses the menu rows it KNOWS transmit, by
         * label, from the manual - and its own note says a reworded row is
         * unguarded and several of those rows key at full PA voltage with no
         * SWR protection. So the interlock applies here too: off-subnet gets
         * no keystrokes into the radio's menus at all. */
        if (!tx_subnet_allows_req(req, "QMX terminal key", term_err, sizeof(term_err))) {
            cJSON_Delete(root);
            httpd_resp_set_status(req, "403 Forbidden");
            httpd_resp_set_type(req, "application/json");
            cJSON *rj = cJSON_CreateObject();
            if (rj) {
                cJSON_AddBoolToObject(rj, "ok", false);
                cJSON_AddStringToObject(rj, "err", term_err);
                cJSON_AddBoolToObject(rj, "tx_interlock", true);
            }
            char *rs = rj ? cJSON_PrintUnformatted(rj) : NULL;
            if (rj) cJSON_Delete(rj);
            httpd_resp_sendstr(req, rs ? rs : "{\"ok\":false,\"tx_interlock\":true}");
            if (rs) free(rs);
            return ESP_OK;
        }
        const cJSON *jk = cJSON_GetObjectItem(root, "key");
        ok = cJSON_IsString(jk) &&
             qmx_term_key_checked(jk->valuestring, term_err, sizeof(term_err));
        if (!ok) err = term_err[0] ? term_err : "no session";
    } else if (!strcmp(action, "text")) {
        // Typing a value into a menu field. One character at a time through the
        // same path as a key, so there is a single place that writes to the port.
        /* Same interlock as "key" - this IS a key, one character at a time. */
        if (!tx_subnet_allows_req(req, "QMX terminal text", term_err, sizeof(term_err))) {
            cJSON_Delete(root);
            httpd_resp_set_status(req, "403 Forbidden");
            httpd_resp_set_type(req, "application/json");
            cJSON *rj = cJSON_CreateObject();
            if (rj) {
                cJSON_AddBoolToObject(rj, "ok", false);
                cJSON_AddStringToObject(rj, "err", term_err);
                cJSON_AddBoolToObject(rj, "tx_interlock", true);
            }
            char *rs = rj ? cJSON_PrintUnformatted(rj) : NULL;
            if (rj) cJSON_Delete(rj);
            httpd_resp_sendstr(req, rs ? rs : "{\"ok\":false,\"tx_interlock\":true}");
            if (rs) free(rs);
            return ESP_OK;
        }
        const cJSON *jt = cJSON_GetObjectItem(root, "text");
        if (cJSON_IsString(jt)) {
            ok = true;
            for (const char *p = jt->valuestring; *p && ok; p++) {
                char one[2] = { *p, 0 };
                ok = qmx_term_key_checked(one, term_err, sizeof(term_err));
            }
        }
        if (!ok) err = term_err[0] ? term_err : "no session";
    } else {
        err = "unknown action";
    }
    cJSON_Delete(root);

    char body[256];
    if (ok) snprintf(body, sizeof(body), "{\"ok\":true}");
    else    snprintf(body, sizeof(body), "{\"ok\":false,\"error\":\"%s\"}", err ? err : "failed");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
}

/* ⛔⛔ THE BROWSER'S OWN LOG, INTO THE SERIAL CAPTURE.
 *
 * Operator, 2026-10-30, after I had asked him eight times whether a web
 * gesture still misbehaved: "Why are you asking me time after time if its
 * still jumping - is it because you cannot check it your self? I am NOT your
 * instrument! Then hurry up implementing web screen logs to the capture so
 * that you can see exactly what happens."
 *
 * He is right. Every other subsystem on this board writes to the capture and
 * the one that runs in a browser did not, so the only way to learn what the
 * page did was to ask a person to watch it - which is slow, lossy, and not
 * his job. The capture is the diagnostic record; the browser belongs in it.
 *
 * Deliberately plain: a POST of text, logged at INFO under "weblog" with the
 * page's own millisecond stamp preserved. No JSON schema to keep in step, and
 * no reply body worth parsing - a logger that can fail the caller is a logger
 * people stop calling. It answers 204 whatever happens. */
static esp_err_t weblog_handler(httpd_req_t *req)
{
    char buf[512];
    int len = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (len > 0) {
        buf[len] = 0;
        /* One line per message: a newline from the page would otherwise forge
         * log lines in the capture, which is the one file that has to be
         * trustworthy. */
        for (int i = 0; i < len; i++)
            if (buf[i] == 0x0A || buf[i] == 0x0D) buf[i] = ' ';
        ESP_LOGI("weblog", "%s", buf);
    }
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static const httpd_uri_t uri_weblog = {
    .uri = "/api/weblog", .method = HTTP_POST, .handler = weblog_handler,
};

static const httpd_uri_t uri_term_get = {
    .uri = "/api/term", .method = HTTP_GET, .handler = term_get_handler,
};

static const httpd_uri_t uri_term_post = {
    .uri = "/api/term", .method = HTTP_POST, .handler = term_post_handler,
};

// Background upload task — processes QRZ/eQSL uploads without blocking httpd.
// Results stored in s_last_upload for polling via /api/upload_status.
static void upload_task(void *arg)
{
    (void)arg;
    upload_request_t up;

    while (xQueueReceive(s_upload_queue, &up, portMAX_DELAY) == pdTRUE) {
        // Free the CPU + TX path for the outbound TLS connection for the whole
        // upload. dsp_set_transfer_quiet stops fft_task (pri 4) preempting this
        // upload task (pri 3) and cascades FT8 to idle; the WS pause yields the
        // single SDIO->C6 link from the ~10 fps stream. The SD archive lock
        // blocks the SD-mirror task's periodic FatFs writes (diag log every
        // ~3s, plus an ADIF mirror right after the QSO that's usually what
        // triggered this upload) - both that traffic and the WiFi C6 link
        // share one physical SDMMC host on the ESP32-P4, and overlapping
        // SDMMC activity on both slots during a sustained HTTPS upload has
        // corrupted the WiFi RPC link permanently (no auto-recovery) in the
        // field. Best-effort: if the SD task is wedged the upload still
        // proceeds, just without this protection. All three resumed/released
        // in every case below.
        dsp_set_transfer_quiet(true);
        webserver_ws_set_paused(true);
        bool sd_locked = sd_archive_lock(5000);
        // A rotation renumbers every record; it never runs while this batch
        // holds the lock (adif_log_rotate tries once and leaves it for the
        // next boot).
        adif_log_upload_lock();
        if (up.kind == UPLOAD_QRZ) {
            qrz_upload_result_t result;
            qrz_upload_pending(&result);
            if (s_upload_mutex) xSemaphoreTake(s_upload_mutex, portMAX_DELAY);
            s_last_upload.uploaded = result.uploaded;
            s_last_upload.failed = result.failed;
            strncpy(s_last_upload.error, result.error, sizeof(s_last_upload.error) - 1);
            s_last_upload.error[sizeof(s_last_upload.error) - 1] = '\0';
            s_last_upload.busy = false;
            if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);
        } else if (up.kind == UPLOAD_EQSL) {
            eqsl_upload_result_t result;
            eqsl_upload_pending(&result);
            if (s_upload_mutex) xSemaphoreTake(s_upload_mutex, portMAX_DELAY);
            s_last_upload.uploaded = result.uploaded;
            s_last_upload.failed = result.failed;
            strncpy(s_last_upload.error, result.error, sizeof(s_last_upload.error) - 1);
            s_last_upload.error[sizeof(s_last_upload.error) - 1] = '\0';
            s_last_upload.busy = false;
            if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);
        } else if (up.kind == UPLOAD_CLOUDLOG) {
            cloudlog_upload_result_t result;
            cloudlog_upload_pending(&result);
            if (s_upload_mutex) xSemaphoreTake(s_upload_mutex, portMAX_DELAY);
            s_last_upload.uploaded = result.uploaded;
            s_last_upload.failed = result.failed;
            strncpy(s_last_upload.error, result.error, sizeof(s_last_upload.error) - 1);
            s_last_upload.error[sizeof(s_last_upload.error) - 1] = '\0';
            s_last_upload.busy = false;
            if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);
        } else if (up.kind == UPLOAD_LOTW) {
            lotw_upload_result_t result;
            lotw_upload_pending(&result);
            if (s_upload_mutex) xSemaphoreTake(s_upload_mutex, portMAX_DELAY);
            s_last_upload.uploaded = result.uploaded;
            s_last_upload.failed = result.failed;
            strncpy(s_last_upload.error, result.error, sizeof(s_last_upload.error) - 1);
            s_last_upload.error[sizeof(s_last_upload.error) - 1] = '\0';
            strncpy(s_last_upload.note, result.note, sizeof(s_last_upload.note) - 1);
            s_last_upload.note[sizeof(s_last_upload.note) - 1] = '\0';
            s_last_upload.busy = false;
            if (s_upload_mutex) xSemaphoreGive(s_upload_mutex);
        }
        // Stagger the resume - releasing the SD lock, the WS pause, and the
        // DSP quiet all at once (as this used to) means the SD archive
        // task's pent-up write (it was locked out for the whole upload,
        // typically with a fresh ADIF-dirty flag from the very QSO that
        // triggered the upload) fires at the *exact instant* the WS stream
        // and FFT/FT8 also slam back to full activity - a worse concurrent
        // SDMMC/WiFi burst than steady-state operation, right at the
        // release point. Field-reproduced: WiFi died 4-5s after the upload
        // popup, not during the upload itself, which is exactly the gap
        // between the old simultaneous release and the SD task's next
        // write actually landing. Release SD first and give it a moment to
        // do that write while WS/DSP are still quiet, then resume those.
        adif_log_upload_unlock();
        if (sd_locked) sd_archive_unlock();
        vTaskDelay(pdMS_TO_TICKS(1500));
        webserver_ws_set_paused(false);
        dsp_set_transfer_quiet(false);
    }
}

/* ⛔ A FAILED REGISTRATION USED TO BE SILENT. httpd keeps a fixed array of
 * max_uri_handlers, and once it is full every further httpd_register_uri_handler()
 * returns ESP_ERR_HTTPD_HANDLERS_FULL - which the fifty call sites below all
 * ignored. The symptom is not an error anywhere: it is one endpoint answering
 * 404 and nothing in the log, and the endpoint that loses is whichever was
 * added last.
 *
 * The comment on max_uri_handlers tried to hold the count in prose ("48 API + 5
 * file-browser + headroom") and had rotted to 56-against-55 by 2026-10-09,
 * which is the same rot CLAUDE.md records for the standing-patch count. A
 * number in a comment cannot keep up with a list in code, so this counts them
 * instead and says so at the end. Route through reg(), never
 * httpd_register_uri_handler() directly. */
/* Comfortably above the real list. filebrowser.c adds 5 of these and
 * webserver_ws.c 1, neither through reg(), so the summary line below counts
 * only this file's - which is why it names its own total rather than implying
 * it is all of them. */
#define WEB_MAX_URI_HANDLERS 80

static int s_reg_ok, s_reg_fail;

static void reg(const httpd_uri_t *u)
{
    esp_err_t e = httpd_register_uri_handler(s_server, u);
    if (e == ESP_OK) { s_reg_ok++; return; }
    s_reg_fail++;
    ESP_LOGE(TAG, "register %s FAILED: %s - raise max_uri_handlers",
             u->uri, esp_err_to_name(e));
}

esp_err_t webserver_start(void)
{
    if (s_server != NULL) { ESP_LOGD(TAG, "Already running"); return ESP_OK; }
    s_reg_ok = s_reg_fail = 0;   // webserver_stop()/start() may run again

    // Create background upload queue + task + mutex (priority 3: below audio/FT8, above idle)
    if (!s_upload_mutex) {
        s_upload_mutex = xSemaphoreCreateMutex();
        if (!s_upload_mutex) {
            ESP_LOGE(TAG, "Could not create upload mutex");
            return ESP_FAIL;
        }
    }
    if (!s_upload_queue) {
        s_upload_queue = xQueueCreate(1, sizeof(upload_request_t));
        if (!s_upload_queue) {
            ESP_LOGE(TAG, "Could not create upload queue");
            vSemaphoreDelete(s_upload_mutex);
            s_upload_mutex = NULL;
            return ESP_FAIL;
        }
    }
    if (!s_upload_task) {
        // Allocate the task stack from PSRAM (not the scarce internal DRAM that
        // SDIO/USB DMA depend on). The upload task only does network/TLS work,
        // never runs in ISR context, so a PSRAM stack is safe here.
        // 8192 -> 12288: this task runs QRZ/eQSL/Cloudlog/LoTW upload code,
        // each with its own qmx_settings_t local, generous not incremental -
        // see sd_archive.c's comment for why.
        if (xTaskCreateWithCaps(upload_task, "upload", 14336, NULL, 3, &s_upload_task,
                                MALLOC_CAP_SPIRAM) != pdPASS) {
            ESP_LOGE(TAG, "Could not create upload task");
            vQueueDelete(s_upload_queue);
            s_upload_queue = NULL;
            vSemaphoreDelete(s_upload_mutex);
            s_upload_mutex = NULL;
            return ESP_FAIL;
        }
    }

    httpd_config_t config  = HTTPD_DEFAULT_CONFIG();
    config.server_port     = 80;
    // ⚠ 14336, RAISED 2026-10-10. The history matters, because the number was
    // cut on a measurement that no longer holds:
    //   2026-08-28 (util/dma_owners, #283/#284): HWM 8,056 B FREE of 12,800 B,
    //     a peak use of ~4.7 KB, while the MALLOC_CAP_DMA pool had 1.9 KB left
    //     and the SD card could no longer be mounted. 10240 was chosen then,
    //     and this comment claimed it "still leaves ~5.5 KB spare".
    //   2026-10-10 (action stack_hwm, v1.16.12-104): 1,412 B free at idle,
    //     1,300 B free after serving 1.84 MB of /ss.bmp, 177 KB of /, 73 KB of
    //     forge.min.js and three passes of every safe GET. Peak use is
    //     therefore ~8.94 KB, NOT 4.7 KB. The "~5.5 KB spare" line was false by
    //     a factor of four and is the reason this was nearly shipped at 87%
    //     stack use.
    // ⛔ 8.94 KB is a FLOOR, not the peak: the deepest handlers named below
    // (/api/lotw_cert and the ADIF clear/delete SPIFFS writes) did NOT run in
    // that session, and neither did any TLS upload. Overflow here is a crash,
    // so the margin is deliberately generous rather than incremental.
    // Cost is ~4 KB of the DMA-capable pool, which measured 29.7 KB free at
    // T+120s settle - 25.6 KB after this, still far above the 1.9 KB at which
    // the August SD-mount failure happened.
    // ⛔ Do NOT "reclaim" it from ws_push_task because its watermark looks
    // roomy (3,164 B free of 4,096 on the same run). A watermark only reports
    // paths already taken - see the warning in the stack_hwm handler.
    // ⛔ Do NOT move this stack to PSRAM via config.task_caps. Several handlers
    // write SPIFFS on the httpd task itself (/api/lotw_cert, the ADIF clear and
    // delete paths), flash writes run with the cache off, and a task whose
    // stack is in PSRAM cannot run in that state - see the warning at the top
    // of util/psram_task.h, hardware-confirmed by the #218 OTA panic.
    config.stack_size      = WEB_HTTPD_STACK_SIZE;
    /* ⛔ DO NOT TRY TO KEEP THE EXACT COUNT IN THIS COMMENT. It said
     * "48 API + 5 file-browser + headroom" against a 55 that the real list had
     * already outgrown - 51 here + 5 in filebrowser.c + 1 for /ws is 57 - so
     * one endpoint was being refused with nothing in the log. reg() below now
     * counts and complains; this number only has to be comfortably above the
     * list, and 80 costs 80 pointers of PSRAM-backed config. */
    config.max_uri_handlers = WEB_MAX_URI_HANDLERS;
    config.lru_purge_enable = true;
    /* ⛔ BELOW rx_audio (3), 2026-11-15 (T201). The IDF default is 5 with no
     * core affinity, so a request could run on core 1 above the audio task.
     * Measured on bench1 (f3c7e7fd, per-frame task snapshot): in an 87 ms
     * rx_audio frame httpd ran 35 ms, rx_audio itself 19 ms - one of the
     * ~60 s stalls that each made a codec underrun. At 2 a request uses
     * core-1 idle time (25-45 %); keying runs in its own tasks (rtty_tx 7). */
    config.task_priority   = 2;
    // LWIP_MAX_SOCKETS is 16; httpd reserves 3, so up to 13 sessions are safe.
    // Give the browser headroom (WS + /api polls + reconnect bursts) so a stale
    // session can be LRU-purged instead of bouncing new connects off ENFILE.
    //
    // 13 -> 8, and the three slots given back in #232 come with them.
    //
    // ⛔⛔ 13 IS IDF's CEILING FOR A DEVICE WHERE httpd IS THE ONLY USER OF THE
    // TABLE, and this one is not. httpd_main.c refuses anything above
    // CONFIG_LWIP_MAX_SOCKETS - 3, so 13 reserves the ENTIRE 16 for httpd and
    // its three internals - while rigctld's listener, RBN, the DX cluster,
    // pskreporter's UDP socket, mDNS and every outbound TLS feed draw on the
    // same table.
    //
    // The consequence is not that httpd is merely greedy. It is that httpd can
    // NEVER REACH ITS OWN LIMIT, so lru_purge_enable - the mechanism that exists
    // to reclaim an idle session - can never fire. lwIP runs out first and every
    // new connection is refused, for ever, while httpd sits there believing it
    // has room.
    //
    // ⭐ WATCHED HAPPENING, 2026-09-07, which is what settles it. With ONE
    // browser open and its other tabs closed, sock_owners reported 15 of 16 in
    // use with NINE httpd sessions to that browser, unchanged 145 s later - and
    // churning, three peer ports changed between two readings, so sessions were
    // being replaced while the total never fell. The WebSocket had taken the
    // last slot and every /api/status poll was refused: the page drew a live
    // spectrum at 9.6 fps with band, mode, frequency, clock and battery all
    // showing "--".
    //
    // At 8, httpd hits its own limit while lwIP still has ~5 free, so the purge
    // engages and evicts httpd's OWN oldest idle session instead of everyone
    // being refused. The WebSocket is not the victim: webserver_ws.c refreshes
    // its LRU position on every send (the v1.9.x fix), which is precisely the
    // bug that made 10 unsafe before and is fixed.
    //
    // ⚠ A ramp test that morning did NOT reproduce this and I wrongly used that
    // to argue the arithmetic was not the whole story. Half-open connections are
    // not what fills the table; a real browser is.
    config.max_open_sockets = 8;

    /* #345 - "stalls spanning a few seconds" (Samuel W7STF), and the mechanism
     * was REPRODUCED FROM A DESK rather than inferred: plain TCP connections to
     * port 80 sending a PARTIAL request (headers, no terminating blank line)
     * and held open were closed STRICTLY ONE AT A TIME, 5.1 s apart, at the IDF
     * default recv_wait_timeout.
     *
     * esp_http_server has ONE worker task and no multi-worker option, so an
     * incomplete request holds it for the whole timeout and N of them stall the
     * entire web UI for 5N seconds. Nothing exotic produces one: a phone that
     * slept mid-request, a tab closed while loading, a client that walked out of
     * WiFi range.
     *
     * ⛔ THIS IS NOT #313 AND MUST NOT BE FOLDED INTO IT. During that test the
     * socket table peaked at 11 of 16 with zero SOCKET TABLE EXHAUSTED and zero
     * accept errors. The two are indistinguishable from a browser and are
     * different faults.
     *
     * ⚠ 2 s is a JUDGEMENT, not a measurement. It cuts each stall by 60%, and a
     * few hundred bytes of request headers are well inside 2 s even on poor
     * WiFi since TCP retransmits sooner - but a genuinely slow client now gets
     * less grace, and that lands on exactly the people least likely to report
     * it. If anyone reports requests failing on a weak link, this is the first
     * thing to put back. It SHORTENS a stall; it does not remove one - the real
     * cure would be a second worker, which this server cannot do. */
    config.recv_wait_timeout = 2;

    ESP_LOGI(TAG, "Starting HTTP server on port %d", config.server_port);
    // httpd_start()'s task creation needs a contiguous ~10.5 KB internal-RAM
    // block (config.stack_size above). It runs on the got-IP path, which lands
    // squarely inside the boot-time trough where WiFi/BLE/the TLS feeds are all
    // still converging on the same pool - measured 2026-09-20: ESP_ERR_HTTPD_TASK
    // at 32.8 s of a boot where MALLOC_CAP_DMA sat at 151 B for the previous
    // 30 s. Unlike that trough's other victim (sd_archive's write retry), a
    // one-shot failure here was never retried at all - no web UI for the rest
    // of the session, silently. Retry with the trough's own timescale: the
    // measured episode cleared inside ~60 s.
    esp_err_t err = ESP_FAIL;
    for (int attempt = 1; attempt <= 10; attempt++) {
        err = httpd_start(&s_server, &config);
        if (err == ESP_OK) break;
        ESP_LOGW(TAG, "httpd_start failed (%d/10): %s - retrying in 3 s",
                 attempt, esp_err_to_name(err));
        s_server = NULL;
        vTaskDelay(pdMS_TO_TICKS(3000));
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed after 10 attempts: %s - no web UI this session",
                 esp_err_to_name(err));
        s_server = NULL;
        return err;
    }

    reg(&uri_root);
    reg(&uri_status);
    reg(&uri_cmd);
    reg(&uri_ss_bmp);
    reg(&uri_log);
    reg(&uri_log_saved);
    reg(&uri_gps);
    reg(&uri_js8);
    reg(&uri_adif_get);
    reg(&uri_rxaudio_wav);
    reg(&uri_slot_wav);
    reg(&uri_slot_json);
    reg(&uri_rxaudio_json);
    reg(&uri_adif_check);
    reg(&uri_adif_clear);
    reg(&uri_adif_import);
    reg(&uri_award_import);
    reg(&uri_award_get);
    reg(&uri_adif_import_sd);
    reg(&uri_adif_delete);
    reg(&uri_adif_edit);
    reg(&uri_qrz_key);
    reg(&uri_qrz_upload);
    reg(&uri_upload_status);
    reg(&uri_signal);
    reg(&uri_rxaudio_tune);
    reg(&uri_drawer_map_get);
    reg(&uri_drawer_map_post);
    reg(&uri_wf_get);
    reg(&uri_tone_get);
    reg(&uri_tone_post);
    reg(&uri_memory_get);
    reg(&uri_memory_post);
    reg(&uri_settings_get);
    reg(&uri_settings_post);
    reg(&uri_shortcuts_get);
    reg(&uri_shortcuts_post);
    reg(&uri_wspr);
    reg(&uri_decodes);
    reg(&uri_psk_rx);
    reg(&uri_sched);       // T116 scheduled events, same list as the Tab5 pane
    reg(&uri_help);
    reg(&uri_manual);
    reg(&uri_eqsl_creds);
    reg(&uri_qrz_lookup_creds);
    reg(&uri_hamqth_creds);
    reg(&uri_eqsl_upload);
    reg(&uri_cloudlog_creds);
    reg(&uri_cloudlog_upload);
    reg(&uri_lotw_cert);
    reg(&uri_lotw_upload);
    reg(&uri_lotw_tq8);
    reg(&uri_forge_js);
    reg(&uri_rnnoise_wasm);
    reg(&uri_config_get);
    reg(&uri_config_post);
    reg(&uri_pic);
    reg(&uri_pic_upload);
    reg(&uri_voice_get);
    reg(&uri_voice_post);
#ifdef QMX_CW_DEEP
    reg(&uri_cw_deep_feed);
#endif
    reg(&uri_term_get);
    reg(&uri_term_post);
    reg(&uri_weblog);
    filebrowser_register(s_server);   // /files + /api/files + /api/file
    webserver_ws_start(s_server);

    /* The count, measured. A nonzero fail here is an endpoint that will 404
     * for no visible reason - see reg(). */
    if (s_reg_fail)
        ESP_LOGE(TAG, "%d of %d URI handlers were REFUSED - endpoints are missing",
                 s_reg_fail, s_reg_ok + s_reg_fail);
    else
        ESP_LOGI(TAG, "%d URI handlers registered here, +5 files +1 /ws (max %d)",
                 s_reg_ok, WEB_MAX_URI_HANDLERS);

    ESP_LOGI(TAG, "HTTP server started");
    MEM_LEDGER("httpd + ws start");   // DMA-pool bracket, 2026-10-04
    return ESP_OK;
}

void webserver_stop(void)
{
    if (s_server == NULL) return;
    ESP_LOGI(TAG, "Stopping HTTP server");
    webserver_ws_stop();
    httpd_stop(s_server);
    s_server = NULL;

    if (s_upload_task) {
        // Created with xTaskCreateWithCaps -> must free the PSRAM stack with the
        // matching deleter.
        vTaskDeleteWithCaps(s_upload_task);
        s_upload_task = NULL;
    }
    if (s_upload_queue) {
        vQueueDelete(s_upload_queue);
        s_upload_queue = NULL;
    }
    if (s_upload_mutex) {
        vSemaphoreDelete(s_upload_mutex);
        s_upload_mutex = NULL;
    }
}
