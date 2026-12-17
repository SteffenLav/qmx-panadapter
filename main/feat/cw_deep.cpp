#include "cw_deep.h"
#include "cw_deep_fe.h"
#include "cw_deep_ctc.h"
#include "dl_model_base.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <math.h>
#include <string.h>

static const char *TAG = "cw_deep";

extern const uint8_t cw_model_start[] asm("_binary_cw_int8_espdl_start");

#define WIN_SAMPLES   (12 * CWD_RATE)      /* the model takes 800 frames = 12 s */
#define RING          (WIN_SAMPLES + 2 * CWD_RATE)
#define MODEL_FRAMES  800
#define OUT_FRAMES    400
#define STEP_SAMPLES  CWD_RATE             /* one model run per second of audio. Measured: step 4 s gives CER 10.7 %,
                                              step 1 s gives 0.0 % (m20_6db). A run is 0.7 s in the priority-1 task;
                                              runs back to back at HIGH priority reset the Tab5 (F05) */
#define MIN_SAMPLES   (2 * CWD_RATE)
#define TEXT_CAP      256

static dl::Model *s_model;
static float *s_ring;                      /* last RING samples, ring[i % RING] is sample i */
static float *s_spec;                      /* (WIN_SAMPLES / 48 + 1) * 3 */
static float *s_logits;                    /* OUT_FRAMES * 42 */
static float *s_sums, *s_w;
static cwds_t s_st;
static long   s_total;                     /* samples received */
static long   s_next_run;
static char   s_text[TEXT_CAP];
static size_t s_text_n;
static int    s_run_ms;
static int8_t *s_dump_in, *s_dump_out;     /* PSRAM, test only */
static bool   s_dump_ok;
static SemaphoreHandle_t s_lock;           /* ring, text, counters */
static SemaphoreHandle_t s_wake;           /* feed -> worker */
static volatile bool s_stopping;           /* stop requested: the worker starts no new window */
static volatile bool s_busy;               /* a window is queued or running */
static long   s_job_end;
static bool   s_job_final;                 /* last window of a stream: flush the pending text */
static TaskHandle_t s_task;                /* created once, never deleted (WithCaps + vTaskDelete leaks) */
#define DUMP_OUT_BYTES (400 * CWDS_CLASSES * 4)   /* float32 output */

bool cw_deep_running(void) { return s_model != nullptr; }
int  cw_deep_last_run_ms(void) { return s_run_ms; }

void cw_deep_stop(void)
{
    /* ⛔ Set the flag FIRST. Without it the catch-up run below keeps s_busy true whenever a run takes
     * longer than the step, this wait timed out, and the model was deleted under the running worker
     * (null Model::run, panic on bench1 2026-12-17). */
    s_stopping = true;
    for (int i = 0; i < 150 && s_busy; i++) vTaskDelay(pdMS_TO_TICKS(100));   /* let a running window end */
    if (s_busy) { ESP_LOGE(TAG, "stop: worker still busy after 15 s, model kept"); return; }
    delete s_model; s_model = nullptr;
    heap_caps_free(s_ring); heap_caps_free(s_spec); heap_caps_free(s_logits);
    heap_caps_free(s_sums); heap_caps_free(s_w);
    s_ring = s_spec = s_logits = s_sums = s_w = nullptr;
}

bool cw_deep_start(void)
{
    cw_deep_stop();
    if (s_model) return false;           /* stop refused: worker busy */
    s_stopping = false;
    s_ring   = (float *)heap_caps_malloc(RING * sizeof(float), MALLOC_CAP_SPIRAM);
    s_spec   = (float *)heap_caps_malloc((WIN_SAMPLES / CWD_HOP + 2) * CWD_BINS * sizeof(float), MALLOC_CAP_SPIRAM);
    s_logits = (float *)heap_caps_malloc(OUT_FRAMES * CWDS_CLASSES * sizeof(float), MALLOC_CAP_SPIRAM);
    s_sums   = (float *)heap_caps_calloc(CWDS_ROWS * CWDS_CLASSES, sizeof(float), MALLOC_CAP_SPIRAM);
    s_w      = (float *)heap_caps_calloc(CWDS_ROWS, sizeof(float), MALLOC_CAP_SPIRAM);
    if (!s_ring || !s_spec || !s_logits || !s_sums || !s_w) { ESP_LOGE(TAG, "no PSRAM"); cw_deep_stop(); return false; }
    /* CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=16384 puts every small allocation in internal RAM first,
     * and a Model is ~190 module and tensor objects. Force PSRAM while it is built (F05). */
    size_t int_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    heap_caps_malloc_extmem_enable(0);
    s_model = new dl::Model((const char *)cw_model_start, fbs::MODEL_LOCATION_IN_FLASH_RODATA);
    heap_caps_malloc_extmem_enable(16384);
    ESP_LOGW(TAG, "model built: internal %u -> %u B", (unsigned)int_before, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    auto &in = s_model->get_inputs(), &out = s_model->get_outputs();
    if (in.size() != 1 || out.size() != 1 ||
        in.begin()->second->get_size() != MODEL_FRAMES * CWD_BINS ||
        out.begin()->second->get_size() != OUT_FRAMES * CWDS_CLASSES) {
        ESP_LOGE(TAG, "unexpected model shape (in %d out %d)", in.size() == 1 ? in.begin()->second->get_size() : -1,
                 out.size() == 1 ? out.begin()->second->get_size() : -1);
        cw_deep_stop(); return false;
    }
    cwds_init(&s_st, s_sums, s_w);
    s_total = 0; s_next_run = MIN_SAMPLES; s_text_n = 0; s_text[0] = 0;
    ESP_LOGI(TAG, "model loaded: input exp %d, output exp %d",
             (int)in.begin()->second->exponent, (int)out.begin()->second->exponent);
    return true;
}

/* Run the model on audio [start_sample, end_sample); logits go to s_logits, returns frames. */
static int run_window(long start_sample, long end_sample)
{
    long n = end_sample - start_sample;
    if (n > WIN_SAMPLES) n = WIN_SAMPLES;
    static float *tmp;                      /* linear copy of the ring slice */
    if (!tmp) tmp = (float *)heap_caps_malloc(WIN_SAMPLES * sizeof(float), MALLOC_CAP_SPIRAM);
    if (!tmp) return 0;
    for (long i = 0; i < n; i++) tmp[i] = s_ring[(start_sample + i) % RING];
    size_t fr = cwd_spectrogram(tmp, (size_t)n, s_spec);
    if (!fr) return 0;
    if (fr > MODEL_FRAMES) fr = MODEL_FRAMES;
    dl::TensorBase *in = s_model->get_inputs().begin()->second;
    int8_t *q = (int8_t *)in->get_element_ptr();
    float scale = ldexpf(1.0f, -(int)in->exponent);
    for (size_t i = 0; i < (size_t)MODEL_FRAMES * CWD_BINS; i++) {
        float v = i < fr * CWD_BINS ? s_spec[i] : 0.0f;   /* zero padding, as in the PC test */
        long r = lroundf(v * scale);
        q[i] = (int8_t)(r > 127 ? 127 : (r < -128 ? -128 : r));
    }
    int64_t t0 = esp_timer_get_time();
    /* No global malloc-limit flip here. heap_caps_malloc_extmem_enable() is global: for the length of a run
     * EVERY task's small allocations (mutexes, spinlocks) would land in PSRAM. Hypothesis (2026-12-17), under
     * test: that caused the rst:0x7 WDT resets and the spinlock_release assert (core 1 in the PIE context
     * save, core 0 in the panic handler). Internal RAM is protected instead by the standing patch
     * apply_esp_dl_conv_scratch_psram.ps1. */
    s_model->run();
    s_run_ms = (int)((esp_timer_get_time() - t0) / 1000);
    ESP_LOGW(TAG, "run %d ms, internal free %u min %u, largest %u", s_run_ms,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    dl::TensorBase *out = s_model->get_outputs().begin()->second;
    /* The model ends in log_softmax, so its output tensor is float32, not int8.
     * Reading it as int8 gave a period-4 byte pattern and a 0 % argmax match
     * against the PC model (F05). Both types are handled. */
    const bool out_f32 = out->get_dtype() == dl::DATA_TYPE_FLOAT;
    const size_t out_bytes = (size_t)OUT_FRAMES * CWDS_CLASSES * (out_f32 ? 4 : 1);
    if (!s_dump_in) { s_dump_in = (int8_t *)heap_caps_malloc(800 * CWD_BINS, MALLOC_CAP_SPIRAM); s_dump_out = (int8_t *)heap_caps_malloc(DUMP_OUT_BYTES, MALLOC_CAP_SPIRAM); }
    if (s_dump_in && s_dump_out && out_bytes <= DUMP_OUT_BYTES) { memcpy(s_dump_in, q, 800 * CWD_BINS); memcpy(s_dump_out, out->get_element_ptr(), out_bytes); s_dump_ok = true; }
    int nout = (int)((fr - 1) / 2 + 1);
    if (out_f32) {
        memcpy(s_logits, out->get_element_ptr(), (size_t)nout * CWDS_CLASSES * sizeof(float));
    } else {
        const int8_t *o = (const int8_t *)out->get_element_ptr();
        float os = ldexpf(1.0f, (int)out->exponent);
        for (int i = 0; i < nout * CWDS_CLASSES; i++) s_logits[i] = o[i] * os;
    }
    return nout;
}

static void worker(void *)
{
    for (;;) {
        xSemaphoreTake(s_wake, portMAX_DELAY);
        long end = s_job_end;
        if (s_model) {
            long sf = cwds_window_start(&s_st, end);
            int nout = run_window(sf * CWDS_HOP, end);
            if (nout > 0) {
                cwds_add_window(&s_st, sf, s_logits, nout, false);
                char t[64];
                size_t k = cwds_take(&s_st, s_job_final, t, sizeof t);
                xSemaphoreTake(s_lock, portMAX_DELAY);
                for (size_t j = 0; j < k && s_text_n + 1 < TEXT_CAP; j++) s_text[s_text_n++] = t[j];
                s_text[s_text_n] = 0;
                xSemaphoreGive(s_lock);
            }
        }
        /* A run that took longer than the step leaves a window due: run it now rather than
         * waiting for the next feed, so no second of audio is skipped (F05). */
        if (s_model && !s_stopping && !s_job_final && s_total >= s_next_run) {
            s_job_end = s_total;
            s_next_run = s_total + STEP_SAMPLES;
            xSemaphoreGive(s_wake);
        } else {
            s_busy = false;
        }
    }
}

void cw_deep_flush(void)
{
    s_stopping = true;                /* no catch-up chain: let the running window end */
    for (int i = 0; i < 200 && s_busy; i++) vTaskDelay(pdMS_TO_TICKS(100));
    if (!s_model || !s_task || s_busy || s_total < MIN_SAMPLES) { s_stopping = false; return; }
    s_job_end = s_total; s_job_final = true; s_busy = true;
    xSemaphoreGive(s_wake);
    for (int i = 0; i < 200 && s_busy; i++) vTaskDelay(pdMS_TO_TICKS(100));
    s_job_final = false;
    s_stopping = false;
}

void cw_deep_feed(const float *audio, size_t n)
{
    if (!s_model) return;
    if (!s_lock) { s_lock = xSemaphoreCreateMutex(); s_wake = xSemaphoreCreateBinary(); }
    if (!s_task && s_lock && s_wake) {
        /* Core 1, priority 1 (below every other task), stack in PSRAM. On the Tab5 the esp-dl PIE kernels end in an
         * HP watchdog reset at the first run (core 1 in rtos_save_pie_coproc). Falsified as causes: task affinity,
         * PSRAM stack, global malloc-limit flip, esp-dl worker stack 4096. Without PIE kernels no reset, 95 s per run.
         * F05 is parked; QMX_CW_DEEP stays OFF. */
        /* Stack in PSRAM: internal RAM is nearly full, a 6144 B internal stack failed to allocate (2026-12-17)
         * and no run started. Core 1 only: a stack in PSRAM was NOT the cause of the earlier WDT resets. */
        if (xTaskCreatePinnedToCoreWithCaps(worker, "cw_deep", 8192, NULL, 1, &s_task, 1, MALLOC_CAP_SPIRAM) != pdPASS) {
            ESP_LOGE(TAG, "worker task not created, internal free %u largest %u",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
            s_task = NULL; return;
        }
    }
    if (!s_task) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (size_t i = 0; i < n; i++) s_ring[(s_total + (long)i) % RING] = audio[i];
    s_total += (long)n;
    xSemaphoreGive(s_lock);
    if (s_total >= s_next_run && !s_busy && !s_stopping) {
        s_job_end = s_total;
        s_next_run = s_total + STEP_SAMPLES;
        s_busy = true;
        xSemaphoreGive(s_wake);
    }
}

size_t cw_deep_take(char *out, size_t cap)
{
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t n = s_text_n < cap - 1 ? s_text_n : cap - 1;
    memcpy(out, s_text, n); out[n] = 0;
    memmove(s_text, s_text + n, s_text_n - n + 1); s_text_n -= n;
    if (s_lock) xSemaphoreGive(s_lock);
    return n;
}

bool cw_deep_dump(signed char *in, signed char *out)
{
    if (!s_dump_ok) return false;
    memcpy(in, s_dump_in, 800 * CWD_BINS); memcpy(out, s_dump_out, DUMP_OUT_BYTES);
    return true;
}
