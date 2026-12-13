#include "wefax.h"
#include <math.h>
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

void wefax_shift(wefax_t *w, int px)
{
    w->pos -= (double)px / WEFAX_W;
    w->pos -= floor(w->pos);
    w->px = (int)(w->pos * WEFAX_W);
    w->sum = 0;
    w->cnt = 0;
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
            int at = phasing_pulse(w->line);
            // Align once the pulse is away from the edge by more than 3 px.
            if (at > 3 && at < WEFAX_W - 3) {
                wefax_shift(w, at);
                if (ev_cb) ev_cb(WEFAX_EV_PHASED, user);
            }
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
