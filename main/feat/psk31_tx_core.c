// F07: see psk31_tx_core.h.
#include "psk31_tx_core.h"
#include "psk31_varicode.h"
#include <math.h>
#include <string.h>

#define TX_PI 3.14159265358979f

void psk31_txc_init(psk31_txc_t *c, int rate_hz, float tone_hz)
{
    memset(c, 0, sizeof *c);
    psk31_txc_set_audio(c, rate_hz, tone_hz);
    c->pre = PSK31_TXC_PREAMBLE;
    c->post = PSK31_TXC_POSTAMBLE;
}

void psk31_txc_set_audio(psk31_txc_t *c, int rate_hz, float tone_hz)
{
    c->sps = rate_hz * (c->fast ? 2 : 4) / 125;   // rate / 62.5, or / 31.25
    c->n = c->sps;                          // forces the first symbol
    c->osc_re = 1.0f;
    c->osc_im = 0.0f;
    c->step_re = cosf(2.0f * TX_PI * tone_hz / rate_hz);
    c->step_im = sinf(2.0f * TX_PI * tone_hz / rate_hz);
}

void psk31_txc_set_fast(psk31_txc_t *c, bool fast, int rate_hz, float tone_hz)
{
    c->fast = fast;
    psk31_txc_set_audio(c, rate_hz, tone_hz);
}

int psk31_txc_cancel(psk31_txc_t *c)
{
    int n = c->len;
    c->len = 0;
    return n;
}

bool psk31_txc_push(psk31_txc_t *c, const char *text)
{
    int need = 0;
    for (const char *p = text; *p; p++) if ((unsigned char)*p < 128) need++;
    if (need > PSK31_TXC_CAP - c->len) return false;
    for (const char *p = text; *p; p++)
        if ((unsigned char)*p < 128) c->q[(c->head + c->len++) % PSK31_TXC_CAP] = *p;
    if (need > 0) { c->end = false; c->idle = 0; }
    return true;
}

void psk31_txc_end(psk31_txc_t *c) { c->end = true; }

int psk31_txc_queued(const psk31_txc_t *c) { return c->len; }

// The next symbol: sets prev/cur. False = the over is complete.
static bool next_symbol(psk31_txc_t *c, int idle_max, psk31_txc_char_cb_t cb, void *user)
{
    int bit = 0;
    for (;;) {
        if (c->phase == 0) {                                   // preamble
            if (c->pre > 0) { c->pre--; bit = 0; break; }
            c->phase = 1;
            continue;
        }
        if (c->phase == 1) {                                   // data
            if (c->code && *c->code) { bit = *c->code++ - '0'; break; }
            if (c->zeros > 0) { c->zeros--; bit = 0; break; }
            if (c->len > 0) {
                char ch = c->q[c->head];
                c->head = (c->head + 1) % PSK31_TXC_CAP;
                c->len--;
                c->code = psk31_varicode[(unsigned char)ch];
                c->zeros = 2;
                c->idle = 0;
                if (cb) cb(ch, user);
                continue;
            }
            if (c->end || c->idle >= idle_max) { c->phase = 2; continue; }
            c->idle++;
            bit = 0;
            break;
        }
        if (c->phase == 2) {                                   // postamble
            if (c->post > 0) { c->post--; bit = 1; break; }
            c->phase = 3;
            continue;
        }
        if (c->phase == 3) {                                   // ramp down
            c->prev = c->cur;
            c->cur = 0.0f;
            c->phase = 4;
            return true;
        }
        return false;
    }
    c->prev = c->cur;
    if (c->prev == 0.0f) c->cur = 1.0f;                        // ramp up
    else c->cur = bit ? c->prev : -c->prev;
    return true;
}

int psk31_txc_fill(psk31_txc_t *c, float *out, int n, int idle_max,
                   psk31_txc_char_cb_t cb, void *user)
{
    int i = 0;
    while (i < n) {
        if (c->n >= c->sps) {
            if (!next_symbol(c, idle_max, cb, user)) break;
            c->n = 0;
        }
        float a = (c->prev + c->cur) * 0.5f
                + (c->prev - c->cur) * 0.5f * cosf(TX_PI * c->n / c->sps);
        out[i++] = a * c->osc_re;
        float re = c->osc_re * c->step_re - c->osc_im * c->step_im;
        c->osc_im = c->osc_re * c->step_im + c->osc_im * c->step_re;
        c->osc_re = re;
        if (++c->renorm >= 1024) {
            float g = 1.0f / sqrtf(c->osc_re * c->osc_re + c->osc_im * c->osc_im);
            c->osc_re *= g; c->osc_im *= g; c->renorm = 0;
        }
        c->n++;
    }
    return i;
}
