#include "cw_deep_ctc.h"
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SEG_SAMPLES   (12 * 3200)
#define LEFT_CTX_FRAMES   133      /* round(4 s * 33.33) */
#define GUARD_FRAMES      67       /* round(2 s * 33.33) */
#define WORD_GAP_FRAMES   67       /* ceil(134 / 2) */
#define LEFT_RAMP_S       2.0f
#define RIGHT_RAMP_S      1.0f
#define FPS               (3200.0f / CWDS_HOP)

/* Model symbols (model_narrow.onnx.json "chars"); class 41 is the CTC blank. */
static const char g_chars[CWDS_CLASSES] = ",./0123456789?ABCDEFGHIJKLMNOPQRSTUVWXYZ  ";
#define g_space 40

bool cwds_init(cwds_t *s, float *sums, float *weights)
{
    if (!sums || !weights) return false;
    s->sums = sums; s->weights = weights;
    cwds_reset(s);
    return true;
}

void cwds_reset(cwds_t *s)
{
    s->row_base = s->covered_end = s->frozen_end = s->committed_end = 0;
    s->prev = 0; s->blank_frames = 0; s->has_text = false; s->transcript = false;
    memset(s->sums, 0, sizeof(float) * CWDS_ROWS * CWDS_CLASSES);
    memset(s->weights, 0, sizeof(float) * CWDS_ROWS);
}

static long context_start(const cwds_t *s)
{
    long v = s->frozen_end - LEFT_CTX_FRAMES;
    return v > 0 ? v : 0;
}

long cwds_window_start(const cwds_t *s, long end_sample)
{
    long a = context_start(s);
    long b = (long)ceil((double)(end_sample - MAX_SEG_SAMPLES) / CWDS_HOP);
    return a > b ? a : b;
}

static float smooth(float v)
{
    float t = v < 0 ? 0 : (v > 1 ? 1 : v);
    return t * t * (3.0f - 2.0f * t);
}

static void log_softmax(const float *in, float *out)
{
    float pk = in[0];
    for (int i = 1; i < CWDS_CLASSES; i++) if (in[i] > pk) pk = in[i];
    float sum = 0;
    for (int i = 0; i < CWDS_CLASSES; i++) sum += expf(in[i] - pk);
    float lse = pk + logf(sum);
    for (int i = 0; i < CWDS_CLASSES; i++) out[i] = in[i] - lse;
}

/* log-softmax, max over +-1 frame (except blank), log-softmax again */
static void dilated(const float *logits, int n, float *out)
{
    float *lp = malloc(sizeof(float) * (size_t)n * CWDS_CLASSES);
    if (!lp) return;
    for (int f = 0; f < n; f++) log_softmax(logits + (size_t)f * CWDS_CLASSES, lp + (size_t)f * CWDS_CLASSES);
    for (int f = 0; f < n; f++) {
        float row[CWDS_CLASSES];
        for (int c = 0; c < CWDS_CLASSES; c++) {
            float m = lp[(size_t)f * CWDS_CLASSES + c];
            if (f > 0 && lp[(size_t)(f - 1) * CWDS_CLASSES + c] > m) m = lp[(size_t)(f - 1) * CWDS_CLASSES + c];
            if (f + 1 < n && lp[(size_t)(f + 1) * CWDS_CLASSES + c] > m) m = lp[(size_t)(f + 1) * CWDS_CLASSES + c];
            row[c] = m;
        }
        row[CWDS_BLANK] = lp[(size_t)f * CWDS_CLASSES + CWDS_BLANK];
        log_softmax(row, out + (size_t)f * CWDS_CLASSES);
    }
    free(lp);
}

void cwds_add_window(cwds_t *s, long start_frame, const float *logits, int n, bool final)
{
    if (n <= 0) { if (final) s->frozen_end = s->covered_end; return; }
    long end_frame = start_frame + n;
    float *lp = malloc(sizeof(float) * (size_t)n * CWDS_CLASSES);
    if (!lp) return;
    dilated(logits, n, lp);
    long first = s->frozen_end - start_frame; if (first < 0) first = 0;
    for (long f = first; f < n; f++) {
        float l = start_frame == 0 ? INFINITY : (float)f / FPS;
        float r = final ? INFINITY : (float)(n - 1 - f) / FPS;
        float w = smooth(l / LEFT_RAMP_S) * smooth(r / RIGHT_RAMP_S);
        if (w < 1e-3f) w = 1e-3f;
        long row = start_frame + f - s->row_base;
        if (row < 0 || row >= CWDS_ROWS) continue;
        for (int c = 0; c < CWDS_CLASSES; c++) s->sums[row * CWDS_CLASSES + c] += w * lp[(size_t)f * CWDS_CLASSES + c];
        s->weights[row] += w;
    }
    free(lp);
    if (end_frame > s->covered_end) s->covered_end = end_frame;
    if (final) s->frozen_end = s->covered_end;
    else if (end_frame - GUARD_FRAMES > s->frozen_end) s->frozen_end = end_frame - GUARD_FRAMES;
}

typedef struct { int ch; long start, end; } span_t;

static void drop_before(cwds_t *s, long frame)
{
    long d = frame - s->row_base;
    if (d <= 0) return;
    if (d > CWDS_ROWS) d = CWDS_ROWS;
    memmove(s->sums, s->sums + d * CWDS_CLASSES, sizeof(float) * (CWDS_ROWS - d) * CWDS_CLASSES);
    memmove(s->weights, s->weights + d, sizeof(float) * (CWDS_ROWS - d));
    memset(s->sums + (CWDS_ROWS - d) * CWDS_CLASSES, 0, sizeof(float) * d * CWDS_CLASSES);
    memset(s->weights + (CWDS_ROWS - d), 0, sizeof(float) * d);
    s->row_base += d;
}

size_t cwds_take(cwds_t *s, bool final, char *out, size_t cap)
{
    if (cap) out[0] = 0;
    long start = s->committed_end;
    long nf = s->covered_end - start;
    if (nf <= 0 || nf > CWDS_ROWS) return 0;
    int *argmax = malloc(sizeof(int) * (size_t)nf), *idx = malloc(sizeof(int) * (size_t)nf);
    span_t *sp = malloc(sizeof(span_t) * (size_t)nf);
    if (!argmax || !idx || !sp) { free(argmax); free(idx); free(sp); return 0; }
    for (long f = 0; f < nf; f++) {
        long row = start + f - s->row_base;
        float best = -1e30f; int bi = 0;
        for (int c = 0; c < CWDS_CLASSES; c++) {
            float v;
            if (row >= 0 && row < CWDS_ROWS && s->weights[row] > 0) v = s->sums[row * CWDS_CLASSES + c] / s->weights[row];
            else v = c == CWDS_BLANK ? 0.0f : -30.0f;
            if (v > best) { best = v; bi = c; }
        }
        argmax[f] = idx[f] = bi;
    }
    /* word gaps become spaces */
    int previous = s->prev == 1 ? -2 : (s->prev == 2 ? g_space : -1);
    long fr = 0;
    while (fr < nf) {
        if (idx[fr] != CWDS_BLANK) { previous = idx[fr]; fr++; continue; }
        long rs = fr;
        while (fr < nf && idx[fr] == CWDS_BLANK) fr++;
        int following = fr < nf ? idx[fr] : -1;
        long run = fr - rs + (rs == 0 ? s->blank_frames : 0);
        if (run >= WORD_GAP_FRAMES && previous != -1 && previous != g_space && following >= 0 && following != g_space)
            for (long k = rs; k < fr; k++) idx[k] = g_space;
    }
    int ns = 0, prev_i = -1; span_t *act = NULL;
    for (long f = 0; f < nf; f++) {
        int i = idx[f];
        if (i == CWDS_BLANK) { prev_i = -1; act = NULL; continue; }
        if (i == prev_i) { if (act) act->end = start + f; continue; }
        prev_i = i;
        sp[ns].ch = i; sp[ns].start = sp[ns].end = start + f; act = &sp[ns++];
    }
    long limit = final ? LONG_MAX : s->frozen_end;
    int count = 0;
    for (int i = 0; i < ns; i++) {
        if (sp[i].end + 1 >= limit) break;
        if (g_chars[sp[i].ch] != ' ') count = i + 1;
    }
    size_t o = 0;
    bool starts_word = !s->has_text || s->prev == 2;
    if (count > 0) {
        bool lead = starts_word, pend = false, any = false;
        char txt[512]; size_t t = 0;
        for (int i = 0; i < count; i++) {
            if (g_chars[sp[i].ch] == ' ') { if (!any) lead = true; else pend = true; continue; }
            if (pend) { if (t < sizeof txt - 2) txt[t++] = ' '; pend = false; }
            if (t < sizeof txt - 2) txt[t++] = g_chars[sp[i].ch];
            any = true;
        }
        txt[t] = 0;
        if (t) {
            if (lead && s->transcript && o + 1 < cap) out[o++] = ' ';
            for (size_t k = 0; k < t && o + 1 < cap; k++) out[o++] = txt[k];
            out[o] = 0;
            s->transcript = true;
        }
        s->has_text = true;
        s->committed_end = sp[count - 1].end + 1;
        s->prev = 1; s->blank_frames = 0;
    }
    long next_start = -1;
    for (int i = count; i < ns; i++) if (g_chars[sp[i].ch] != ' ') { next_start = sp[i].start; break; }
    long rel = final ? s->covered_end : s->frozen_end;
    if (next_start >= 0 && next_start < rel) rel = next_start;
    rel -= 1;
    int p = s->prev, bf = s->blank_frames;
    for (long f = s->committed_end; f < rel; f++) {
        if (argmax[f - start] == g_space) { p = 2; bf = 0; } else bf++;
    }
    if (rel > s->committed_end) { s->prev = p; s->blank_frames = bf; s->committed_end = rel; }
    drop_before(s, s->committed_end);
    free(argmax); free(idx); free(sp);
    return o;
}
