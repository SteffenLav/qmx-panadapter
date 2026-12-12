// Olivia MFSK - see olivia.h.
#include "olivia.h"
#include <math.h>
#include <string.h>

#define PI_F        3.14159265358979f
#define SCRAMBLE    0xE257E6D0291574ECULL
#define SCR_SHIFT   13
#define SQUELCH     4.0f      // block score; noise alone stays near 3
#define SCORE_CAP   20.0f
#define SCORE_ALPHA 0.5f

const olivia_mode_t olivia_modes[] = {
    {8, 250}, {4, 125}, {8, 125}, {4, 250}, {16, 500}, {8, 500}, {4, 500},
    {32, 1000}, {16, 1000}, {8, 1000},
};
const int olivia_nmodes = sizeof olivia_modes / sizeof olivia_modes[0];

bool olivia_mode_ok(int tones, int bw)
{
    for (int i = 0; i < olivia_nmodes; i++)
        if (olivia_modes[i].tones == tones && olivia_modes[i].bw == bw) return true;
    return false;
}

static int log2i(int v) { int n = 0; while (v > 1) { v >>= 1; n++; } return n; }

// Walsh-Hadamard transforms, unnormalised.
static void fht(float *d)
{
    for (int step = 1; step < OLIVIA_SYMS; step *= 2)
        for (int p = 0; p < OLIVIA_SYMS; p += 2 * step)
            for (int q = p; q < p + step; q++) {
                float a = d[q], b = d[q + step];
                d[q] = b + a;
                d[q + step] = b - a;
            }
}

static void ifht(float *d)
{
    for (int step = OLIVIA_SYMS / 2; step; step /= 2)
        for (int p = 0; p < OLIVIA_SYMS; p += 2 * step)
            for (int q = p; q < p + step; q++) {
                float a = d[q], b = d[q + step];
                d[q] = a - b;
                d[q + step] = a + b;
            }
}

static bool scr_bit(int ch, int t) { return (SCRAMBLE >> ((ch * SCR_SHIFT + t) & 63)) & 1; }

// ---- receive ---------------------------------------------------------------

static void fft(float *re, float *im, int n)
{
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int len = 2; len <= n; len *= 2) {
        float a = -2.0f * PI_F / len, wr = cosf(a), wi = sinf(a);
        for (int i = 0; i < n; i += len) {
            float cr = 1.0f, ci = 0.0f;
            for (int k = i; k < i + len / 2; k++) {
                int m = k + len / 2;
                float xr = re[m] * cr - im[m] * ci, xi = re[m] * ci + im[m] * cr;
                re[m] = re[k] - xr; im[m] = im[k] - xi;
                re[k] += xr; im[k] += xi;
                float nr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = nr;
            }
        }
    }
}

bool olivia_rx_init(olivia_rx_t *r, int fs_hz, float centre_hz, int tones, int bw)
{
    if (!olivia_mode_ok(tones, bw) || fs_hz < OLIVIA_RX_RATE || fs_hz % OLIVIA_RX_RATE) return false;
    memset(r, 0, sizeof *r);
    r->tones = tones;
    r->bits = log2i(tones);
    r->sym_len = OLIVIA_RX_RATE * tones / bw;
    r->decim = fs_hz / OLIVIA_RX_RATE;
    r->ntaps = 16 * r->decim;
    if (2 * r->sym_len > OLIVIA_MAX_FFT || r->ntaps > OLIVIA_MAX_TAPS) return false;
    r->fs = (float)fs_hz;
    r->centre_hz = centre_hz;
    r->osc_re = 1.0f;
    r->step_re = cosf(-2.0f * PI_F * centre_hz / fs_hz);
    r->step_im = sinf(-2.0f * PI_F * centre_hz / fs_hz);
    // Low pass, 850 Hz: the widest mode plus the search reaches 625 Hz.
    float sum = 0.0f;
    for (int i = 0; i < r->ntaps; i++) {
        float x = i - (r->ntaps - 1) / 2.0f;
        float f = 2.0f * 850.0f / fs_hz;
        float s = x == 0.0f ? f : sinf(PI_F * f * x) / (PI_F * x);
        float w = 0.54f - 0.46f * cosf(2.0f * PI_F * i / (r->ntaps - 1));
        r->taps[i] = s * w;
        sum += r->taps[i];
    }
    for (int i = 0; i < r->ntaps; i++) r->taps[i] /= sum;
    for (int i = 0; i < 2 * r->sym_len; i++)
        r->window[i] = 0.5f - 0.5f * cosf(2.0f * PI_F * i / (2 * r->sym_len));
    return true;
}

float olivia_rx_offset_hz(const olivia_rx_t *r)
{
    return r->best_off * (OLIVIA_RX_RATE / (2.0f * r->sym_len));
}

// The bit values of one symbol, for every frequency offset.
static void soft_bits(olivia_rx_t *r, int slot)
{
    float re[OLIVIA_MAX_FFT], im[OLIVIA_MAX_FFT];
    const int n = 2 * r->sym_len;
    for (int i = 0; i < n; i++) {
        int j = (r->win_pos + i) % n;
        re[i] = r->win_re[j] * r->window[i];
        im[i] = r->win_im[j] * r->window[i];
    }
    fft(re, im, n);
    for (int o = 0; o < OLIVIA_NOFF; o++) {
        float sum[OLIVIA_MAX_BITS] = {0}, total = 1e-20f;
        for (int s = 0; s < r->tones; s++) {
            int bin = (2 * s - (r->tones - 1) + o - OLIVIA_FOFF) & (n - 1);
            float e = re[bin] * re[bin] + im[bin] * im[bin];
            int v = s;                          // Gray to binary
            v ^= v >> 4; v ^= v >> 2; v ^= v >> 1;
            total += e;
            for (int b = 0; b < r->bits; b++) sum[b] += (v >> b) & 1 ? -e : e;
        }
        for (int b = 0; b < r->bits; b++)
            r->soft[r->tstep][o][slot][b] = sum[b] / total;
    }
}

// Decodes the block that ends with symbol `slot`. Returns its score.
static float block_decode(const olivia_rx_t *r, int p, int o, int slot, char *out)
{
    float total = 0.0f;
    for (int f = 0; f < r->bits; f++) {
        float d[OLIVIA_SYMS];
        for (int t = 0; t < OLIVIA_SYMS; t++) {
            float x = r->soft[p][o][(slot + 1 + t) % OLIVIA_SYMS][(f + t) % r->bits];
            d[t] = scr_bit(f, t) ? -x : x;
        }
        fht(d);
        int peak = 0;
        float sq = 0.0f;
        for (int i = 0; i < OLIVIA_SYMS; i++) {
            sq += d[i] * d[i];
            if (fabsf(d[i]) > fabsf(d[peak])) peak = i;
        }
        float rest = (sq - d[peak] * d[peak]) / (OLIVIA_SYMS - 1);
        float s = fabsf(d[peak]) / sqrtf(rest + 1e-12f);
        total += s > SCORE_CAP ? SCORE_CAP : s;
        if (out) out[f] = (char)(d[peak] < 0 ? peak + OLIVIA_SYMS : peak);
    }
    return total / r->bits;
}

static void symbol_done(olivia_rx_t *r, olivia_char_cb_t cb, void *user)
{
    const int slot = (int)(r->nsym % OLIVIA_SYMS);
    r->nsym++;
    if (r->nsym < OLIVIA_SYMS) return;
    for (int p = 0; p < OLIVIA_TSTEPS; p++)
        for (int o = 0; o < OLIVIA_NOFF; o++)
            r->score[slot][p][o] += SCORE_ALPHA * (block_decode(r, p, o, slot, NULL) - r->score[slot][p][o]);

    int bk = 0, bp = 0, bo = 0;
    float best = -1.0f;
    for (int k = 0; k < OLIVIA_SYMS; k++)
        for (int p = 0; p < OLIVIA_TSTEPS; p++)
            for (int o = 0; o < OLIVIA_NOFF; o++)
                if (r->score[k][p][o] > best) { best = r->score[k][p][o]; bk = k; bp = p; bo = o; }
    r->best = best;
    r->best_off = bo - OLIVIA_FOFF;
    if (best < SQUELCH) r->open = false;

    // One block per 64 symbols; the gap stops a moving sync from repeating one.
    if (slot != bk || r->nsym - r->last_block <= OLIVIA_SYMS / 2) return;
    if (best < SQUELCH && !r->no_squelch) return;
    r->last_block = r->nsym;
    r->open = best >= SQUELCH;
    char c[OLIVIA_MAX_BITS];
    // The averaged score stays high for some blocks after the signal ends, so
    // the block itself must pass too. Measured: 3 after the end, 7.7 or more
    // on a signal at -10 dB.
    if (block_decode(r, bp, bo, slot, c) < SQUELCH && !r->no_squelch) return;
    for (int i = 0; i < r->bits; i++)
        if (cb && (c[i] >= 32 || c[i] == '\n') && c[i] != 127) cb(c[i], user);
}

void olivia_rx_feed(olivia_rx_t *r, const float *re, const float *im, int n,
                    olivia_char_cb_t cb, void *user)
{
    const int win = 2 * r->sym_len, hop = r->sym_len / OLIVIA_TSTEPS;
    for (int i = 0; i < n; i++) {
        float x = re[i] * r->osc_re - im[i] * r->osc_im;
        float y = re[i] * r->osc_im + im[i] * r->osc_re;
        float c = r->osc_re * r->step_re - r->osc_im * r->step_im;
        r->osc_im = r->osc_re * r->step_im + r->osc_im * r->step_re;
        r->osc_re = c;
        if (++r->renorm >= 1024) {
            r->renorm = 0;
            float g = 1.0f / sqrtf(r->osc_re * r->osc_re + r->osc_im * r->osc_im);
            r->osc_re *= g;
            r->osc_im *= g;
        }
        r->dl_re[r->dl_pos] = x;
        r->dl_im[r->dl_pos] = y;
        r->dl_pos = (r->dl_pos + 1) % r->ntaps;
        if (++r->dec_n < r->decim) continue;
        r->dec_n = 0;
        float ar = 0.0f, ai = 0.0f;
        for (int k = 0, j = r->dl_pos; k < r->ntaps; k++) {
            ar += r->taps[k] * r->dl_re[j];
            ai += r->taps[k] * r->dl_im[j];
            if (++j == r->ntaps) j = 0;
        }
        r->win_re[r->win_pos] = ar;
        r->win_im[r->win_pos] = ai;
        r->win_pos = (r->win_pos + 1) % win;
        if (++r->fill < hop) continue;
        r->fill = 0;
        soft_bits(r, (int)(r->nsym % OLIVIA_SYMS));
        if (++r->tstep == OLIVIA_TSTEPS) {
            r->tstep = 0;
            symbol_done(r, cb, user);
        }
    }
}

// ---- transmit --------------------------------------------------------------

enum { TX_START, TX_DATA, TX_STOP, TX_DONE };
#define TONE_STEPS 4        // alternating band edges, start and stop

void olivia_tx_set_audio(olivia_tx_t *t, int rate_hz, float centre_hz)
{
    t->rate = rate_hz;
    t->centre_hz = centre_hz;
    t->sym_len = rate_hz * t->tones / t->bw;
    t->tone_len = rate_hz / 4;
}

void olivia_tx_init(olivia_tx_t *t, int rate_hz, float centre_hz, int tones, int bw)
{
    memset(t, 0, sizeof *t);
    t->tones = tones;
    t->bits = log2i(tones);
    t->bw = bw;
    t->rnd = 0x2545F491u;
    olivia_tx_set_audio(t, rate_hz, centre_hz);
}

bool olivia_tx_push(olivia_tx_t *t, const char *text)
{
    int need = 0;
    for (const char *p = text; *p; p++) if ((unsigned char)*p < 127 && *p != '\r') need++;
    if (need > OLIVIA_TX_CAP - t->len) return false;
    for (const char *p = text; *p; p++)
        if ((unsigned char)*p < 127 && *p != '\r') t->q[(t->head + t->len++) % OLIVIA_TX_CAP] = *p;
    if (need > 0) { t->end = false; t->idle = 0; }
    return true;
}

void olivia_tx_end(olivia_tx_t *t) { t->end = true; }
int  olivia_tx_queued(const olivia_tx_t *t) { return t->len; }
int  olivia_tx_cancel(olivia_tx_t *t) { int n = t->len; t->len = 0; return n; }

// Encodes the next block. False when the over has no more blocks.
static bool next_block(olivia_tx_t *t, int idle_max, olivia_char_cb_t cb, void *user)
{
    if (!t->len) {
        if (t->end || t->idle >= idle_max) return false;
        t->idle++;
    }
    uint8_t bits[OLIVIA_SYMS] = {0};
    for (int f = 0; f < t->bits; f++) {
        int c = 0;
        if (t->len) {
            c = t->q[t->head] & 127;
            t->head = (t->head + 1) % OLIVIA_TX_CAP;
            t->len--;
            if (cb) cb((char)c, user);
        }
        float d[OLIVIA_SYMS] = {0};
        if (c < OLIVIA_SYMS) d[c] = 1.0f;
        else                 d[c - OLIVIA_SYMS] = -1.0f;
        ifht(d);
        for (int s = 0; s < OLIVIA_SYMS; s++) {
            float x = scr_bit(f, s) ? -d[s] : d[s];
            if (x < 0) bits[s] |= (uint8_t)(1u << ((f + s) % t->bits));
        }
    }
    for (int s = 0; s < OLIVIA_SYMS; s++) t->block[s] = bits[s] ^ (bits[s] >> 1);   // Gray
    t->sym = 0;
    t->have_block = true;
    return true;
}

// Moves to the next symbol; the previous one fades out under it.
static void next_symbol(olivia_tx_t *t, int idle_max, olivia_char_cb_t cb, void *user)
{
    t->amp[0] = t->amp[1];
    t->ph_re[0] = t->ph_re[1]; t->ph_im[0] = t->ph_im[1];
    t->st_re[0] = t->st_re[1]; t->st_im[0] = t->st_im[1];
    t->amp[1] = 0.0f;
    if ((!t->have_block || t->sym >= OLIVIA_SYMS) && !next_block(t, idle_max, cb, user)) {
        t->have_block = false;
        return;
    }
    const float spacing = (float)t->bw / t->tones;
    float f = t->centre_hz - (t->bw - spacing) * 0.5f + t->block[t->sym++] * spacing;
    float w = 2.0f * PI_F * f / t->rate;
    t->rnd ^= t->rnd << 13; t->rnd ^= t->rnd >> 17; t->rnd ^= t->rnd << 5;
    // The phase carries over, plus a random quarter turn.
    float a = atan2f(t->ph_im[0], t->ph_re[0]) + ((t->rnd & 1) ? PI_F / 2 : -PI_F / 2);
    t->amp[1] = 1.0f;
    t->ph_re[1] = cosf(a); t->ph_im[1] = sinf(a);
    t->st_re[1] = cosf(w); t->st_im[1] = sinf(w);
}

int olivia_tx_fill(olivia_tx_t *t, float *out, int n, int idle_max,
                   olivia_char_cb_t cb, void *user)
{
    int i = 0;
    while (i < n && t->state != TX_DONE) {
        if (t->state == TX_DATA) {
            if (t->n >= t->sym_len) {
                t->n = 0;
                next_symbol(t, idle_max, cb, user);
                if (t->amp[0] == 0.0f && t->amp[1] == 0.0f) {
                    t->state = TX_STOP;
                    t->step = 0;
                    t->tph = 0.0f;
                    continue;
                }
            }
            // Two Hann windows, half a window apart: their sum is 1.
            float up = 0.5f - 0.5f * cosf(PI_F * t->n / t->sym_len);
            float w[2] = { (1.0f - up) * t->amp[0], up * t->amp[1] };
            float v = 0.0f;
            for (int k = 0; k < 2; k++) {
                if (t->amp[k] == 0.0f) continue;
                v += w[k] * t->ph_re[k];
                float c = t->ph_re[k] * t->st_re[k] - t->ph_im[k] * t->st_im[k];
                t->ph_im[k] = t->ph_re[k] * t->st_im[k] + t->ph_im[k] * t->st_re[k];
                t->ph_re[k] = c;
            }
            out[i++] = v;
            t->n++;
        } else {
            // Start and stop tones at the band edges, 4 x 0.25 s.
            const int ramp = t->tone_len / 8;
            float f = t->centre_hz + ((t->step & 1) ? 0.5f : -0.5f) * t->bw;
            float env = 1.0f;
            int left = t->tone_len - 1 - t->n;
            if (t->n < ramp)    env = 0.5f - 0.5f * cosf(PI_F * t->n / ramp);
            else if (left < ramp) env = 0.5f - 0.5f * cosf(PI_F * left / ramp);
            t->tph += 2.0f * PI_F * f / t->rate;
            if (t->tph > PI_F) t->tph -= 2.0f * PI_F;
            out[i++] = env * cosf(t->tph);
            if (++t->n >= t->tone_len) {
                t->n = 0;
                if (++t->step >= TONE_STEPS) {
                    if (t->state == TX_STOP) { t->state = TX_DONE; continue; }
                    t->state = TX_DATA;
                    t->n = t->sym_len;          // forces the first symbol
                }
            }
        }
    }
    return i;
}
