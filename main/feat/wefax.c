#include "wefax.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI_F 3.14159265f

bool wefax_init(wefax_t *w, int fs_hz, float centre_hz, int lpm)
{
    if (fs_hz < 4000 || lpm < 30 || lpm > 240) return false;
    memset(w, 0, sizeof *w);
    w->fs = (float)fs_hz;
    w->centre_hz = centre_hz;
    w->lpm = lpm;
    w->osc_re = 1.0f;
    float a = -2.0f * PI_F * centre_hz / w->fs;
    w->step_re = cosf(a);
    w->step_im = sinf(a);

    // Windowed sinc, 1100 Hz: the deviation plus the picture detail.
    float fc = 1100.0f / w->fs, sum = 0;
    for (int i = 0; i < WEFAX_TAPS; i++) {
        float x = (float)(i - WEFAX_TAPS / 2);
        float s = x == 0 ? 2 * fc : sinf(2 * PI_F * fc * x) / (PI_F * x);
        w->taps[i] = s * (0.54f - 0.46f * cosf(2 * PI_F * i / (WEFAX_TAPS - 1)));
        sum += w->taps[i];
    }
    for (int i = 0; i < WEFAX_TAPS; i++) w->taps[i] /= sum;

    w->step = (double)lpm / (60.0 * fs_hz);
    w->blk_len = fs_hz / 4;
    w->k300 = 2.0f * cosf(2 * PI_F * 300.0f / w->fs);
    w->k450 = 2.0f * cosf(2 * PI_F * 450.0f / w->fs);
    return true;
}

static void move_edge(wefax_t *w, int px)
{
    w->pos -= (double)px / WEFAX_W;
    w->pos -= floor(w->pos);
    w->px = (int)(w->pos * WEFAX_W);
    w->sum = 0;
    w->cnt = 0;
}

void wefax_shift(wefax_t *w, int px)
{
    move_edge(w, px);
    w->ph_n = 0;                   // the operator moved it: start the fit again
    w->ph_acc = 0;
}

static int by_value(const void *a, const void *b)
{
    float d = *(const float *)a - *(const float *)b;
    return (d > 0) - (d < 0);
}

static float median(float *v, int n)
{
    qsort(v, n, sizeof *v, by_value);
    return n & 1 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2;
}

// Phasing is over: fit a line through the pulse positions. Medians, because a
// noisy line can put a "pulse" anywhere.
static void phasing_done(wefax_t *w, wefax_event_cb_t ev_cb, void *user)
{
    w->phasing_lines = 0;
    int n = w->ph_n, h = n / 2;
    if (n < 20) return;
    float v[WEFAX_PH_MAX];
    for (int i = 0; i < n - h; i++)
        v[i] = (w->ph_u[i + h] - w->ph_u[i]) / (w->ph_x[i + h] - w->ph_x[i]);
    float slope = median(v, n - h);            // pixels per line
    for (int i = 0; i < n; i++) v[i] = w->ph_u[i] - slope * w->ph_x[i];
    float mid = median(v, n);
    // Least squares over the points near that line: whole-pixel positions make
    // the median slope alone too coarse (steps of about 60 ppm).
    float sx = 0, sy = 0, sxx = 0, sxy = 0;
    int good = 0;
    for (int i = 0; i < n; i++) {
        float x = w->ph_x[i], y = w->ph_u[i];
        if (fabsf(y - slope * x - mid) > 3.0f) continue;
        sx += x; sy += y; sxx += x * x; sxy += x * y;
        good++;
    }
    if (good * 10 < n * 7) return;
    float ppm = -(good * sxy - sx * sy) / (good * sxx - sx * sx) / WEFAX_W * 1e6f;
    if (fabsf(ppm) > 500.0f) return;
    w->slant_ppm = ppm;
    if (ev_cb) ev_cb(WEFAX_EV_SLANT, user);
}

// A phasing line holds one pulse of the other colour, 2 to 9 % of the line.
// Returns its centre in pixels, or -1.
static int phasing_pulse(const uint8_t *line)
{
    int white = 0;
    for (int i = 0; i < WEFAX_W; i++) white += line[i] > 127;
    bool pulse_white = white < WEFAX_W / 2;
    int count = pulse_white ? white : WEFAX_W - white;
    if (count < WEFAX_W * 2 / 100 || count > WEFAX_W * 9 / 100) return -1;

    // Longest run, around the end of the line too.
    int best = 0, best_end = 0, len = 0;
    for (int i = 0; i < 2 * WEFAX_W && len < WEFAX_W; i++) {
        if ((line[i % WEFAX_W] > 127) == pulse_white) {
            if (++len > best) { best = len; best_end = i; }
        } else {
            len = 0;
        }
    }
    if (best < count * 8 / 10) return -1;      // not one block
    return (best_end - best / 2 + WEFAX_W) % WEFAX_W;
}

static void tone_block(wefax_t *w, wefax_event_cb_t ev_cb, void *user)
{
    float n = (float)w->blk_len;
    float var = w->v_sq - w->v_sum * w->v_sum / n;
    float p3 = w->g3_1 * w->g3_1 + w->g3_2 * w->g3_2 - w->k300 * w->g3_1 * w->g3_2;
    float p4 = w->g4_1 * w->g4_1 + w->g4_2 * w->g4_2 - w->k450 * w->g4_1 * w->g4_2;
    // Share of the video's power that is in the tone, 0..1.
    float norm = var > 1.0f ? 2.0f / (var * n) : 0.0f;
    float s3 = p3 * norm, s4 = p4 * norm;
    w->g3_1 = w->g3_2 = w->g4_1 = w->g4_2 = w->v_sum = w->v_sq = 0;

    // 1.5 s of tone: a picture does not hold one pitch that long.
    w->run_start = s3 > 0.5f ? w->run_start + 1 : 0;
    w->run_stop = s4 > 0.5f ? w->run_stop + 1 : 0;
    if (w->run_start >= 6 && !w->started) {
        w->started = true;
        w->stopped = false;
        w->phasing_lines = w->lpm * 40 / 60;
        w->ph_n = w->ph_line = w->ph_miss = w->ph_acc = 0;
        w->ph_skip = false;
        if (ev_cb) ev_cb(WEFAX_EV_START, user);
    } else if (w->run_start == 0) {
        w->started = false;
    }
    if (w->run_stop >= 6 && !w->stopped) {
        w->stopped = true;
        w->phasing_lines = 0;
        if (ev_cb) ev_cb(WEFAX_EV_STOP, user);
    } else if (w->run_stop == 0) {
        w->stopped = false;
    }
}

static void video_sample(wefax_t *w, float v, wefax_line_cb_t line_cb,
                         wefax_event_cb_t ev_cb, void *user)
{
    // tone detectors, on the video centred on mid grey
    float c = v - 127.5f;
    float s = c + w->k300 * w->g3_1 - w->g3_2;
    w->g3_2 = w->g3_1; w->g3_1 = s;
    s = c + w->k450 * w->g4_1 - w->g4_2;
    w->g4_2 = w->g4_1; w->g4_1 = s;
    w->v_sum += c;
    w->v_sq += c * c;
    if (++w->blk_n >= w->blk_len) { w->blk_n = 0; tone_block(w, ev_cb, user); }

    // picture
    int px = (int)(w->pos * WEFAX_W);
    if (px >= WEFAX_W) px = WEFAX_W - 1;
    if (px != w->px) {
        if (w->cnt) w->line[w->px] = (uint8_t)(w->sum / w->cnt + 0.5f);
        w->px = px;
        w->sum = 0;
        w->cnt = 0;
    }
    w->sum += v;
    w->cnt++;

    w->pos += w->step;
    if (w->pos >= 1.0) {
        w->pos -= 1.0;
        w->line[w->px] = (uint8_t)(w->sum / w->cnt + 0.5f);
        w->sum = 0;
        w->cnt = 0;
        w->px = 0;
        if (line_cb) line_cb(w->line, user);
        if (w->phasing_lines > 0 && !w->started) {
            w->phasing_lines--;
            w->ph_line++;
            int at = w->ph_skip ? -1 : phasing_pulse(w->line);
            if (at >= 0) {
                float u = (float)(at + w->ph_acc);
                if (w->ph_n) {                 // no jumps of a whole line
                    float last = w->ph_u[w->ph_n - 1];
                    while (u - last > WEFAX_W / 2) u -= WEFAX_W;
                    while (last - u > WEFAX_W / 2) u += WEFAX_W;
                }
                if (w->ph_n < WEFAX_PH_MAX) {
                    w->ph_u[w->ph_n] = u;
                    w->ph_x[w->ph_n++] = (float)w->ph_line;
                }
                w->ph_miss = 0;
                // Align once the pulse is away from the edge by more than 3 px.
                if (at > 3 && at < WEFAX_W - 3) {
                    move_edge(w, at);
                    w->ph_acc += at;
                    w->ph_skip = true;
                    if (ev_cb) ev_cb(WEFAX_EV_PHASED, user);
                }
            } else if (w->ph_skip) {
                w->ph_skip = false;
            } else {
                w->ph_miss++;
            }
            // Six lines without a pulse: the picture has begun. Stop here, so
            // a mark in the picture cannot move the edge.
            if (w->phasing_lines == 0 || (w->ph_n >= 20 && w->ph_miss >= 6))
                phasing_done(w, ev_cb, user);
        }
    }
}

void wefax_feed(wefax_t *w, const float *re, const float *im, int n,
                wefax_line_cb_t line_cb, wefax_event_cb_t ev_cb, void *user)
{
    for (int i = 0; i < n; i++) {
        float xr = re[i], xi = im ? im[i] : 0.0f;
        float mr = xr * w->osc_re - xi * w->osc_im;
        float mi = xr * w->osc_im + xi * w->osc_re;
        float or_ = w->osc_re * w->step_re - w->osc_im * w->step_im;
        w->osc_im = w->osc_re * w->step_im + w->osc_im * w->step_re;
        w->osc_re = or_;
        if (++w->renorm >= 1024) {
            w->renorm = 0;
            float g = 1.0f / sqrtf(w->osc_re * w->osc_re + w->osc_im * w->osc_im);
            w->osc_re *= g;
            w->osc_im *= g;
        }

        // history stored twice, so the filter reads one straight block
        w->hist_re[w->hist_pos] = w->hist_re[w->hist_pos + WEFAX_TAPS] = mr;
        w->hist_im[w->hist_pos] = w->hist_im[w->hist_pos + WEFAX_TAPS] = mi;
        w->hist_pos = (w->hist_pos + 1) % WEFAX_TAPS;
        float fr = 0, fi = 0;
        for (int k = 0; k < WEFAX_TAPS; k++) {
            fr += w->taps[k] * w->hist_re[w->hist_pos + k];
            fi += w->taps[k] * w->hist_im[w->hist_pos + k];
        }

        float dr = fr * w->prev_re + fi * w->prev_im;
        float di = fi * w->prev_re - fr * w->prev_im;
        w->prev_re = fr;
        w->prev_im = fi;
        float hz = atan2f(di, dr) * w->fs / (2.0f * PI_F);
        float v = (hz + WEFAX_DEV_HZ) * (255.0f / (2.0f * WEFAX_DEV_HZ));
        video_sample(w, v < 0 ? 0 : v > 255 ? 255 : v, line_cb, ev_cb, user);
    }
}
