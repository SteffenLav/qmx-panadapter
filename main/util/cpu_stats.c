#include "cpu_stats.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "display.h"
#include "render.h"   /* render_push_spacing - the DATA cadence beside the FRAME cadence */
#include "ui.h"          // ui_bandplan_call_counts, ui_spec_frame_stats
#include "dsp.h"         // dsp_spectrum_mtx_fails - the drops under the cadence
#include "esp_timer.h"

#include "psram_task.h"

static const char *TAG = "cpu";

// v2 (2026-07-13): idle-only O(1) sampler. v1 used uxTaskGetSystemState()
// for a full per-task table — but that byte-walks EVERY task's stack for the
// watermark inside a kernel-lock critical section (several stacks are 64 KB
// and in PSRAM), a multi-ms interrupts-off window every 10 s. That window
// delayed the core-0 MIPI-DSI frame-restart ISR and blanked the panel for a
// frame (the FT4 "full-screen cyan flash") — and core-pinning does NOT
// contain it (hardware-verified): a core-0 task touching the same lock spins
// with its own interrupts off, propagating the stall. So: no walks, ever.
// Per-core idle% (read from the idle tasks' run-time counters, O(1)) is the
// headline number anyway; the full per-task breakdown remains available
// on-demand via the dev-only resmon (POST /api/cmd {resmon}), where a rare
// one-frame blink is an accepted cost of invoking it.
#define CPU_STATS_PERIOD_MS  10000

static void cpu_stats_task(void *arg)
{
    (void)arg;
    uint32_t prev_idle0 = 0, prev_idle1 = 0;
    int64_t  prev_us    = 0;
    bool     prev_valid = false;

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(CPU_STATS_PERIOD_MS));
        // A single TCB field read per core (short critical section, no
        // walks). Run-time counters are esp_timer µs.
        uint32_t i0 = (uint32_t)ulTaskGetIdleRunTimeCounterForCore(0);
        uint32_t i1 = (uint32_t)ulTaskGetIdleRunTimeCounterForCore(1);
        int64_t  now = esp_timer_get_time();

        if (prev_valid) {
            uint32_t dt = (uint32_t)(now - prev_us);
            if (dt > 0) {
                // Tenths of a percent; idle counter can't exceed wall time.
                uint32_t p0 = (uint32_t)(((uint64_t)(i0 - prev_idle0) * 1000) / dt);
                uint32_t p1 = (uint32_t)(((uint64_t)(i1 - prev_idle1) * 1000) / dt);
                if (p0 > 1000) p0 = 1000;
                if (p1 > 1000) p1 = 1000;
                // fps alongside idle, because they answer different questions and
                // only one of them is what the operator actually perceives. Both
                // are O(1) counter reads - no heap or stack walk - so this stays
                // safe on a periodic path (see the cyan-flash rule in CLAUDE.md).
                unsigned f10  = display_fps_x10();
                unsigned kpx  = display_inval_kpx_per_s();
                /* Frame SPACING on the same line as the rate, because the two
                 * disagree and only the spacing matches what the operator sees:
                 * the Tab5 renders FASTER than the web waterfall (12.2 vs 10.0
                 * fps, measured 2026-10-05) and looks worse. A mean near the
                 * nominal with a large max is jitter; a mean that is simply
                 * long is a slow renderer. Same O(1) counter read as the rest. */
                display_frame_spacing_t fs;
                display_frame_spacing(&fs);
                ESP_LOGI(TAG, "idle0 %lu.%lu%% idle1 %lu.%lu%% fps %u.%u inval %ukpx/s "
                              "| frame ms min %u mean %u max %u late %u/%u "
                              "| draw ms mean %u max %u",
                         (unsigned long)(p0 / 10), (unsigned long)(p0 % 10),
                         (unsigned long)(p1 / 10), (unsigned long)(p1 % 10),
                         f10 / 10, f10 % 10, kpx,
                         (unsigned)(fs.min_us / 1000), (unsigned)(fs.mean_us / 1000),
                         (unsigned)(fs.max_us / 1000),
                         (unsigned)fs.late, (unsigned)fs.n,
                         (unsigned)(fs.draw_mean_us / 1000),
                         (unsigned)(fs.draw_max_us / 1000));

                /* taskLVGL's EFFECTIVE priority (2026-12-03). esp_lvgl_port held
                 * task_init_mux (a mutex) for the task's life, so a priority it
                 * inherited on the display lock was never dropped: a field log ran
                 * taskLVGL at 18/23 (base 4) for hours and every WSPR burst sent
                 * over USB audio after that got gaps. apply_lvgl_port_task_sem_binary.ps1
                 * fixes it; with it a boost lasts one frame, so a 10 s sample
                 * should almost never see one. Two in a row = the latch is back.
                 * xTaskGetHandle walks the task names once; the read is O(1). */
                static TaskHandle_t s_lvgl;
                static UBaseType_t  s_lvgl_min = 99, s_lvgl_max;
                static unsigned     s_lvgl_hi_run;
                if (!s_lvgl) s_lvgl = xTaskGetHandle("taskLVGL");
                if (s_lvgl) {
                    UBaseType_t lp = uxTaskPriorityGet(s_lvgl);
                    if (lp < s_lvgl_min) s_lvgl_min = lp;
                    if (lp > s_lvgl_max) s_lvgl_max = lp;
                    s_lvgl_hi_run = lp > s_lvgl_min ? s_lvgl_hi_run + 1 : 0;
                    if (s_lvgl_hi_run)
                        ESP_LOGW(TAG, "taskLVGL at priority %u (base %u, max since boot %u, "
                                      "%u sample(s) in a row)%s",
                                 (unsigned)lp, (unsigned)s_lvgl_min, (unsigned)s_lvgl_max,
                                 s_lvgl_hi_run,
                                 s_lvgl_hi_run >= 2 ? " - inherited priority NOT dropped" : "");
                }

                /* Second line, same window: WHERE those pixels were asked for.
                 * The total on the line above swings 6-20 Mpx/s on an
                 * unchanged screen, and the two big canvases cannot account
                 * for the high end - so this names the panel. */
                /* ⭐ THE DATA's cadence, beside the FRAME's. display_frame_spacing
                 * above says how evenly LVGL refreshes land; this says how evenly
                 * the spectrum the operator is watching actually CHANGES. The two
                 * are different questions and the Tab5-vs-web stutter needs both:
                 * 17.6 fps drawing a trace that only moves unevenly still looks
                 * stepped. Nominal is 100 ms. */
                render_push_spacing_t ps;
                render_push_spacing(&ps);
                ESP_LOGI(TAG, "push ms: min %u mean %u max %u late %u/%u"
                              " | in-push ms mean %u max %u",
                         ps.min_us / 1000, ps.mean_us / 1000, ps.max_us / 1000,
                         ps.late, ps.n,
                         ps.push_mean_us / 1000, ps.push_max_us / 1000);

                /* ⭐ THE LAST STAGE: how many FRAMES drew the SAME spectrum.
                 *
                 * The two lines above measure the two cadences separately and
                 * both can read clean while the trace still steps, because
                 * neither can see the relationship between them. The data
                 * changes at exactly 10 Hz and LVGL refreshes at an uneven
                 * ~12 fps, so a spectrum is shown once or twice in an
                 * irregular pattern. That pattern is this line.
                 *
                 * Read it as: 1x steady or 2x steady = smooth; 1x and 2x
                 * mixed = the stutter. `skip` and `lockfail` are frames that
                 * were computed or pushed and never reached the glass - both
                 * were silent until now. */
                ui_spec_frame_stats_t sfs;
                ui_spec_frame_stats(&sfs);
                uint32_t pubfail = 0, getfail = 0;
                dsp_spectrum_mtx_fails(&pubfail, &getfail);
                ESP_LOGI(TAG, "spec frames: %u frames showed %u spectra"
                              " | shown 1x %u 2x %u 3x %u 4x+ %u"
                              " | skip %u lockfail %u wflockfail %u pubfail %u getfail %u"
                              " | age ms mean %u max %u",
                         sfs.frames, sfs.gens,
                         sfs.repeat[0], sfs.repeat[1], sfs.repeat[2], sfs.repeat[3],
                         sfs.skipped, sfs.lock_fail, sfs.wf_lock_fail,
                         (unsigned)pubfail, (unsigned)getfail,
                         sfs.age_mean_us / 1000, sfs.age_max_us / 1000);

                /* Zoomed, the waterfall draws the ZOOM FFT, whose rate is
                 * 46.9/D per second (times ZOOM_OVERLAP_MAX, capped at D) -
                 * not the base rate the line above counts. Printed only
                 * while zoomed, so the unzoomed log is unchanged. */
                {
                    /* ⚠ Gated on the zoom path having RUN, not on the zoom
                     * setting: FT8 and the other full-screen pages keep D=2
                     * but never feed the zoom FFT, and the first version
                     * printed "D=2 0.0 spectra/s" every 10 s there - which
                     * reads as a stall. A real stall (fed, no output) still
                     * prints 0. */
                    static uint32_t zf_last, zc_last;
                    static int64_t  zf_t;
                    uint32_t zf = dsp_zoom_frames(), zc = dsp_zoom_calls();
                    int64_t  now = esp_timer_get_time();
                    int zd = dsp_get_zoom_decim();
                    if (zd > 1 && zc != zc_last && zf_t && now > zf_t)
                        ESP_LOGI(TAG, "zoom: D=%d %.1f spectra/s", zd,
                                 (double)(zf - zf_last) * 1e6 / (double)(now - zf_t));
                    zf_last = zf;
                    zc_last = zc;
                    zf_t    = now;
                }

                /* ⭐ THE ONE LINE THAT DESCRIBES THE MOTION. Every other
                 * counter here measures a stage; this measures the result -
                 * how long each picture stood still before the next replaced
                 * it. Nominal 100 ms, and the SD is the stutter in ms. */
                ESP_LOGI(TAG, "appear ms: n %u min %u mean %u max %u SD %u",
                         sfs.appear_n, sfs.appear_min_us / 1000,
                         sfs.appear_mean_us / 1000, sfs.appear_max_us / 1000,
                         sfs.appear_sd_us / 1000);

                /* Which branch kept the spectrum on the full-canvas
                 * invalidate. partial should dominate on a quiet band. */
                ESP_LOGI(TAG, "partial inval: ok %u | rejected: noarr %u stale %u overlay %u wide %u"
                              " (strips %u, nobuf %u) | band %u x %u px",
                         sfs.pi_partial, sfs.pi_no_array, sfs.pi_stale,
                         sfs.pi_overlay, sfs.pi_wide, sfs.pi_strips, sfs.pi_strips_nobuf,
                         sfs.pi_cols_mean_px, sfs.pi_band_mean_px);

                ESP_LOGI(TAG, "carpet: %u rows -> %u shifts (batch %d)",
                         sfs.wf_rows_written, sfs.wf_shifts,
                         ui_wf_get_shift_batch());

                display_inval_bands_t ib;
                display_inval_bands(&ib);
                ESP_LOGI(TAG, "inval kpx/s: top %u spec %u lbl %u wf %u bp %u bot %u"
                              " | reqs %u max %ukpx",
                         ib.kpx_per_s[0], ib.kpx_per_s[1], ib.kpx_per_s[2],
                         ib.kpx_per_s[3], ib.kpx_per_s[4], ib.kpx_per_s[5],
                         ib.events, ib.max_px / 1000);
                if (ib.fullscreen) {
                    ESP_LOGW(TAG, "inval: %u FULL-SCREEN requests this window "
                                  "(%u kpx each = ~2 waterfall canvases of work)",
                             ib.fullscreen, (unsigned)(DISPLAY_H_RES * DISPLAY_V_RES / 1000));
                }

                /* The band plan's share, resolved into a call rate. bp_calls is
                 * every path into update_bandplan_strip, bp_poll only the
                 * unconditional defensive refresh from cat's poll_task. */
                unsigned bp_calls = 0, bp_poll = 0, bp_skip = 0;
                ui_bandplan_call_counts(&bp_calls, &bp_poll, &bp_skip);
                ESP_LOGI(TAG, "bandplan: %u repaints (%u from CAT poll, %u gated) | "
                              "bp reqs %u = %ukpx/s",
                         bp_calls, bp_poll, bp_skip, ib.reqs[4], ib.kpx_per_s[4]);
            }
        }
        prev_idle0 = i0;
        prev_idle1 = i1;
        prev_us    = now;
        prev_valid = true;
    }
}

esp_err_t cpu_stats_init(void)
{
/* ⚠ Stack raised 2026-10-10. Measured headroom was 920 B of 3072 (70% used)
 * via /api/cmd {"action":"stacks"}. ⛔ That watermark only reports paths
 * ALREADY TAKEN, and nothing here establishes that the
 * widest sampling path had run in that session.
 * This stack is in PSRAM, where 12.6 MB was free, so the margin costs
 * nothing from the internal or DMA pools - see the same lesson paid for
 * twice on the two web stacks in webserver.h. */
    TaskHandle_t h = psram_task_create(cpu_stats_task, "cpu_stats", 6144,
                                       NULL, 1, tskNO_AFFINITY);
    if (!h) {
        ESP_LOGE(TAG, "task create failed; CPU stats disabled");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "per-core idle%% every %d s (in diag log)",
             CPU_STATS_PERIOD_MS / 1000);
    return ESP_OK;
}
