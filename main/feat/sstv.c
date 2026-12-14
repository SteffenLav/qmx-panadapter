// F11: see sstv.h.
#include "sstv.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI_F 3.14159265f
#define MASK (SSTV_RING - 1)
#define FIRST_WIN_MS 10.0f
#ifndef HUNT_AVG
#define HUNT_AVG 1300.0f    // manual start: the pulses' mean, and each one
#define HUNT_ONE 1400.0f
#endif
#define MISSED_MAX 25       // manual start: this score ends the picture
#define FAR_WIN_MS 60.0f    // a lost pulse is looked for this far either side
#define LOST_DROP  4.0f     // power this far down (6 dB) with no pulse ...
#define LOST_MS    2500.0f  // ... for this long: the sender is gone
#define LOST_LINES 6

const sstv_modedef_t sstv_modes[SSTV_NMODES] = {
    /*            name         VIS lines  scan     line     sync   sync at */
    [SSTV_M1]  = { "Martin M1",  44, 256, 146.432f, 446.446f, 4.862f, 0.0f },
    [SSTV_M2]  = { "Martin M2",  40, 256,  73.216f, 226.798f, 4.862f, 0.0f },
    [SSTV_S1]  = { "Scottie S1", 60, 256, 138.240f, 428.220f, 9.0f, 2 * (1.5f + 138.240f) },
    [SSTV_S2]  = { "Scottie S2", 56, 256,  88.064f, 277.692f, 9.0f, 2 * (1.5f + 88.064f) },
    [SSTV_R36] = { "Robot 36",    8, 240,  88.0f,   150.0f,   9.0f, 0.0f },
};

bool sstv_init(sstv_t *s, int fs_hz, float centre_hz)
{
    if (fs_hz < 4000 || fs_hz > 7000) return false;    // the ring holds 1 s
    memset(s, 0, sizeof *s);
    s->fs = (float)fs_hz;
    s->mode = -1;
    s->vis_mode = -1;
    s->hunt = -1;
    s->osc_re = 1.0f;
    float a = -2.0f * PI_F * centre_hz / s->fs;
    s->step_re = cosf(a);
    s->step_im = sinf(a);

    // Windowed sinc, 1100 Hz: VIS bit 1 is 800 Hz below the centre.
    float fc = 1100.0f / s->fs, sum = 0;
    for (int i = 0; i < SSTV_TAPS; i++) {
        float x = (float)(i - SSTV_TAPS / 2);
        float v = x == 0 ? 2 * fc : sinf(2 * PI_F * fc * x) / (PI_F * x);
        s->taps[i] = v * (0.54f - 0.46f * cosf(2 * PI_F * i / (SSTV_TAPS - 1)));
        sum += s->taps[i];
    }
    for (int i = 0; i < SSTV_TAPS; i++) s->taps[i] /= sum;
    return true;
}

void sstv_abort(sstv_t *s) { s->mode = s->vis_mode = s->hunt = -1; }

void sstv_manual(sstv_t *s, int mode)
{
    if (mode < 0 || mode >= SSTV_NMODES) return;
    sstv_abort(s);
    s->hunt = mode;
    s->hunt_at = s->n;
}

static float samples(const sstv_t *s, float ms) { return ms * s->fs / 1000.0f; }

// Mean frequency over [from, from + len) samples (absolute positions).
static float mean_hz(const sstv_t *s, double from, float len)
{
    uint32_t a = (uint32_t)from;
    int n = (int)len;
    if (n < 1) n = 1;
    float sum = 0;
    for (int i = 0; i < n; i++) sum += s->ring[(a + i) & MASK];
    return sum / n;
}

/* A VIS header ends at the newest sample: 1900 leader, 30 ms start bit at
 * 1200, seven data bits LSB first and even parity (1100 = 1, 1300 = 0), 30 ms
 * stop bit at 1200. Each bit is read from its middle 20 ms. */
static int vis_check(sstv_t *s, float *err_out, float *off_out)
{
    const float bit = samples(s, 30), mid = samples(s, 20), edge = samples(s, 5);
    const double stop = (double)s->n - bit, start = stop - 9 * bit;
    if (start < samples(s, 200)) return -1;

    float f = mean_hz(s, stop + edge, mid);           // cheapest test first
    if (f < 1050 || f > 1350) return -1;
    float lead = mean_hz(s, start - samples(s, 180), samples(s, 160));
    float off = lead - 1900.0f;
    if (fabsf(off) > 150.0f) return -1;
    if (fabsf(f - off - 1200.0f) > 60.0f) return -1;
    if (fabsf(mean_hz(s, start + edge, mid) - off - 1200.0f) > 60.0f) return -1;

    int code = 0, ones = 0;
    float err = fabsf(f - off - 1200.0f) + fabsf(mean_hz(s, start + edge, mid) - off - 1200.0f);
    for (int i = 0; i < 8; i++) {
        float b = mean_hz(s, start + (i + 1) * bit + edge, mid) - off;
        int one = b < 1200.0f;
        if (fabsf(b - (one ? 1100.0f : 1300.0f)) > 70.0f) return -1;
        ones += one;
        err += fabsf(b - (one ? 1100.0f : 1300.0f));
        if (i < 7) code |= one << i;
    }
    if (ones & 1) return -1;
    for (int m = 0; m < SSTV_NMODES; m++)
        if (sstv_modes[m].vis == code) { *err_out = err; *off_out = off; return m; }
    return -1;
}

// The pixels of one scan that begins at `from` and lasts scan_ms.
static void scan(const sstv_t *s, double from, float scan_ms, uint8_t *out, int step)
{
    const float pix = samples(s, scan_ms) / SSTV_W;
    for (int x = 0; x < SSTV_W; x++) {
        float f = mean_hz(s, from + x * pix, pix + 0.5f) - s->off_hz;
        float v = (f - 1500.0f) * (255.0f / 800.0f);
        out[x * step] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5f);
    }
}

static uint8_t clip(float v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5f); }

static void yuv_line(sstv_t *s, const uint8_t *y, const uint8_t *ry, const uint8_t *by)
{
    for (int x = 0; x < SSTV_W; x++) {
        float Y = y[x], r = (float)ry[x] - 128.0f, b = (float)by[x] - 128.0f;
        s->rgb[3 * x] = clip(Y + 1.402f * r);
        s->rgb[3 * x + 1] = clip(Y - 0.714f * r - 0.344f * b);
        s->rgb[3 * x + 2] = clip(Y + 1.772f * b);
    }
}

/* Move the line start by the sync pulse found near its expected place: the
 * position where the mean over one sync length is lowest. */
static bool find_sync(const sstv_t *s, double expect, float win_ms, int *off)
{
    const float len = samples(s, sstv_modes[s->mode].sync_ms), win = samples(s, win_ms);
    float best = 1e9f;
    int best_d = 0;
    for (int d = -(int)win; d <= (int)win; d++) {
        float f = mean_hz(s, expect + d, len);
        if (f < best) { best = f; best_d = d; }
    }
    *off = best_d;
    return best - s->off_hz <= 1350.0f;
}

/* The header gives the start of the picture only to a few ms (2..6 ms on the
 * harness), and at 40 % a line the top of every picture came out slanted. So
 * the first line takes the whole error before it is drawn. It is measured on
 * the SECOND line's pulse: the first one can run into the header's stop bit,
 * which is the same 1200 Hz. */
static void sync_first(sstv_t *s)
{
    int d;
    if (find_sync(s, s->start + s->period + samples(s, sstv_modes[s->mode].sync_at_ms),
                  FIRST_WIN_MS, &d))
        s->start += d;
}

/* Manual start. One pulse is not proof in noise, so as many line periods as
 * the ring holds are laid on top of each other: the offset where ALL of them
 * sit at the sync tone wins. */
static bool hunt(sstv_t *s)
{
    const sstv_modedef_t *m = &sstv_modes[s->hunt];
    const float per = samples(s, m->line_ms), len = samples(s, m->sync_ms);
    int k = (int)((SSTV_RING - 64 - len) / per);
    if (k > 6) k = 6;
    const double span = (double)k * per + len + 1;
    if ((double)s->n < span) return false;
    const double base = (double)s->n - span;

    float best = 1e9f;
    int best_d = 0;
    for (int d = 0; d < (int)per; d++) {
        float sum = 0;
        for (int i = 0; i < k; i++) sum += mean_hz(s, base + d + i * (double)per, len);
        if (sum < best) { best = sum; best_d = d; }
    }
    if (best / k > HUNT_AVG) return false;
    const double pulse = base + best_d;
    float tone = 0;
    for (int i = 0; i < k; i++) {
        const double p = pulse + i * (double)per;
        if (mean_hz(s, p, len) > HUNT_ONE) return false;
        tone += mean_hz(s, p + samples(s, 1.0f), len - samples(s, 2.0f));
    }
    float off = tone / k - 1200.0f;
    off = off > 150.0f ? 150.0f : off < -150.0f ? -150.0f : off;

    double start = pulse - samples(s, m->sync_at_ms);
    const double oldest = (double)s->n - SSTV_RING + 64;
    while (start < 0 || start < oldest) start += per;

    if (s->hunt == SSTV_R36) {
        // The 4.5 ms separator says which line of the pair this is:
        // 1500 Hz even (R-Y), 2300 Hz odd (B-Y). Start on an even one.
        float odd = 0;
        for (int i = 0; i < k; i++) {
            const double at = start + i * (double)per + samples(s, 100.0f);
            if (at + samples(s, 4.5f) >= (double)s->n) break;
            const float v = mean_hz(s, at, samples(s, 4.5f)) - off - 1900.0f;
            odd += (i & 1) ? -v : v;
        }
        if (odd > 0) start += per;
    }

    s->mode = s->hunt;
    s->hunt = -1;
    s->manual = true;
    s->missed = 0;
    s->keep = 0;
    s->line = 0;
    s->off_hz = off;
    s->period = per;
    s->start = start;
    return true;
}

/* Audio lost or added (10 ms, one USB or sound card block) moves every later
 * pulse outside the 6 ms window above, and the picture stayed shifted to its
 * end (2026-12-14). So a pulse that is missing twice is looked for much wider:
 * the video never goes down to 1200 Hz. Two lines must agree before the line
 * start jumps, so noise does not move the picture. */
static void find_far(sstv_t *s, double expect)
{
    const float len = samples(s, sstv_modes[s->mode].sync_ms);
    const int win = (int)samples(s, FAR_WIN_MS);
    float best = 1e9f;
    int best_d = 0;
    for (int d = -win; d <= win && expect + d + len < (double)s->n; d++) {
        float f = mean_hz(s, expect + d, len);
        if (f < best) { best = f; best_d = d; }
    }
    if (best - s->off_hz > 1300.0f) { s->cand = 0; return; }
    if (s->cand && abs(best_d - s->cand) <= (int)samples(s, 1.5f)) {
        s->start += best_d;
        s->cand = s->off_run = s->missed = 0;
    } else {
        s->cand = best_d;
    }
}

static void sync_line(sstv_t *s)
{
    const sstv_modedef_t *m = &sstv_modes[s->mode];
    int best_d;
    const bool found = find_sync(s, s->start + samples(s, m->sync_at_ms), 6.0f, &best_d);
    /* Noise finds a "pulse" too often to count lines without one, but it finds
     * them anywhere in the window. A real one is where it is expected. */
    s->synced = found && abs(best_d) <= (int)samples(s, 1.5f);
    if (s->synced) {
        s->missed -= s->missed > 3 ? 3 : s->missed;
        s->off_run = s->cand = 0;
    } else {
        s->missed++;
        if (++s->off_run >= 2) {
            find_far(s, s->start + samples(s, m->sync_at_ms));
            if (!s->off_run) return;                 // jumped: the start is set
        }
    }
    if (!s->missed) s->keep = s->line + 1;           // what follows may be noise
    if (!found) return;                              // no pulse: hold the period
    s->start += 0.4 * best_d;
    s->period += 0.02 * best_d;
    const double nominal = samples(s, m->line_ms);
    if (s->period > nominal * 1.002) s->period = nominal * 1.002;
    if (s->period < nominal * 0.998) s->period = nominal * 0.998;
}

static void picture_begin(sstv_t *s)
{
    s->off_run = s->cand = s->lost = s->pw_n = 0;
    s->pw_sum = s->ref_pw = 0;
    s->cut = s->synced = false;
}

/* The sender stopping is a sudden fall in power AND no more pulses. A fade
 * keeps one of the two: a slow one takes the reference down with it, and a
 * deep one that still carries pulses is a picture worth drawing. */
static bool signal_gone(sstv_t *s)
{
    const float p = s->pw_n ? s->pw_sum / s->pw_n : 0;
    s->pw_sum = 0;
    s->pw_n = 0;
    if (p * LOST_DROP >= s->ref_pw) {
        s->lost = 0;
        if (s->synced) s->ref_pw = s->ref_pw > 0 ? 0.7f * s->ref_pw + 0.3f * p : p;
    } else if (!s->synced) {
        s->lost++;
    }
    int need = (int)(LOST_MS / sstv_modes[s->mode].line_ms);
    if (need < LOST_LINES) need = LOST_LINES;
    return s->lost >= need;
}

static void decode_line(sstv_t *s, sstv_line_cb_t line_cb, void *user)
{
    const sstv_modedef_t *m = &sstv_modes[s->mode];
    if (s->line) sync_line(s);
    else sync_first(s);
    const double t = s->start;
    const float sc = m->scan_ms;

    if (s->mode == SSTV_M1 || s->mode == SSTV_M2) {          // G, B, R
        double at = t + samples(s, 4.862f + 0.572f);
        for (int c = 0; c < 3; c++, at += samples(s, sc + 0.572f))
            scan(s, at, sc, s->rgb + (c == 0 ? 1 : c == 1 ? 2 : 0), 3);
    } else if (s->mode == SSTV_S1 || s->mode == SSTV_S2) {   // G, B, sync, R
        scan(s, t + samples(s, 1.5f), sc, s->rgb + 1, 3);
        scan(s, t + samples(s, 1.5f + sc + 1.5f), sc, s->rgb + 2, 3);
        scan(s, t + samples(s, m->sync_at_ms + 9.0f + 1.5f), sc, s->rgb, 3);
    } else {                                                  // Robot 36
        uint8_t *y = s->y_now, *c = s->c_now;
        scan(s, t + samples(s, 12.0f), 88.0f, y, 1);
        scan(s, t + samples(s, 12.0f + 88.0f + 6.0f), 44.0f, c, 1);
        if (!(s->line & 1)) {                  // even: R-Y, shown with the next
            memcpy(s->y_even, y, SSTV_W);
            memcpy(s->ry, c, SSTV_W);
        } else {
            yuv_line(s, s->y_even, s->ry, c);
            if (line_cb) line_cb(s->line - 1, s->rgb, user);
            yuv_line(s, y, s->ry, c);
            if (line_cb) line_cb(s->line, s->rgb, user);
        }
        return;
    }
    if (line_cb) line_cb(s->line, s->rgb, user);
}

void sstv_feed(sstv_t *s, const float *re, const float *im, int n,
               sstv_line_cb_t line_cb, sstv_event_cb_t ev_cb, void *user)
{
    for (int i = 0; i < n; i++) {
        float xr = re[i], xi = im ? im[i] : 0.0f;
        float mr = xr * s->osc_re - xi * s->osc_im;
        float mi = xr * s->osc_im + xi * s->osc_re;
        float or_ = s->osc_re * s->step_re - s->osc_im * s->step_im;
        s->osc_im = s->osc_re * s->step_im + s->osc_im * s->step_re;
        s->osc_re = or_;
        if (++s->renorm >= 1024) {
            s->renorm = 0;
            float g = 1.0f / sqrtf(s->osc_re * s->osc_re + s->osc_im * s->osc_im);
            s->osc_re *= g;
            s->osc_im *= g;
        }

        // history stored twice, so the filter reads one straight block
        s->hist_re[s->hist_pos] = s->hist_re[s->hist_pos + SSTV_TAPS] = mr;
        s->hist_im[s->hist_pos] = s->hist_im[s->hist_pos + SSTV_TAPS] = mi;
        s->hist_pos = (s->hist_pos + 1) % SSTV_TAPS;
        float fr = 0, fi = 0;
        for (int k = 0; k < SSTV_TAPS; k++) {
            fr += s->taps[k] * s->hist_re[s->hist_pos + k];
            fi += s->taps[k] * s->hist_im[s->hist_pos + k];
        }

        s->pw_sum += fr * fr + fi * fi;
        s->pw_n++;
        float dr = fr * s->prev_re + fi * s->prev_im;
        float di = fi * s->prev_re - fr * s->prev_im;
        s->prev_re = fr;
        s->prev_im = fi;
        s->ring[s->n++ & MASK] = 1900.0f + atan2f(di, dr) * s->fs / (2.0f * PI_F);

        // A header is looked for all the time, so a new one takes over.
        if (s->n % 6 == 0) {
            float err, off;
            int m = vis_check(s, &err, &off);
            if (m >= 0) {
                if (s->vis_mode < 0) s->vis_until = s->n + (uint32_t)samples(s, 40.0f);
                if (s->vis_mode < 0 || err < s->vis_err) {
                    s->vis_mode = m;
                    s->vis_err = err;
                    s->vis_off = off;
                    s->vis_at = s->n;
                }
            }
        }
        if (s->vis_mode >= 0 && s->n >= s->vis_until) {
            const int m = s->vis_mode;
            s->vis_mode = -1;
            s->hunt = -1;
            s->manual = false;
            s->mode = m;
            s->line = 0;
            s->off_hz = s->vis_off;
            s->period = samples(s, sstv_modes[m].line_ms);
            s->start = s->vis_at;
            if (m == SSTV_S1 || m == SSTV_S2) s->start += samples(s, 9.0f);
            picture_begin(s);
            if (ev_cb) ev_cb(m, user);
        }

        if (s->hunt >= 0 && s->n >= s->hunt_at) {
            const uint32_t next = s->n + (uint32_t)samples(s, sstv_modes[s->hunt].line_ms);
            if (!hunt(s)) s->hunt_at = next;
            else {
                picture_begin(s);
                if (ev_cb) ev_cb(s->mode, user);
            }
        }

        if (s->mode < 0) continue;
        // the whole line and the sync search margin must be in the ring
        float ahead = 8.0f;                  // line 0 also reads line 1's pulse
        if (!s->line) ahead += FIRST_WIN_MS + sstv_modes[s->mode].sync_at_ms + sstv_modes[s->mode].sync_ms;
        if ((double)s->n < s->start + s->period + samples(s, ahead)) continue;
        decode_line(s, line_cb, user);
        s->start += s->period;
        if (signal_gone(s)) {
            int keep = s->line - s->lost + 1;        // the lines before it went
            if (keep < 0) keep = 0;
            if (!s->manual || keep < s->keep) s->keep = keep;
            s->cut = true;
            s->mode = -1;
            if (ev_cb) ev_cb(-1, user);
            continue;
        }
        if (++s->line >= sstv_modes[s->mode].lines || (s->manual && s->missed >= MISSED_MAX)) {
            s->mode = -1;
            if (ev_cb) ev_cb(-1, user);
        }
    }
}
