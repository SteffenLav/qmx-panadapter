// F11: see sstv_enc.h.
#include "sstv_enc.h"
#include <math.h>
#include <string.h>

void sstv_enc_init(sstv_enc_t *e, int mode, const uint8_t *rgb, float rate)
{
    memset(e, 0, sizeof *e);
    e->mode = mode;
    e->lines = sstv_modes[mode].lines;
    e->rgb = rgb;
    e->rate = rate;
}

void sstv_enc_set_rate(sstv_enc_t *e, float rate) { e->rate = rate; }

// Luma, or the colour difference this Robot 36 line carries, of one pixel.
static float yuv(const uint8_t *p, int chroma, int line)
{
    float Y = 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2];
    if (!chroma) return Y;
    return line & 1 ? 128 + (p[2] - Y) / 1.772f : 128 + (p[0] - Y) / 1.402f;
}

static float video(float v) { return 1500.0f + (v < 0 ? 0 : v > 255 ? 255 : v) * (800.0f / 255.0f); }

#define TONE(f, d) do { *hz = (f); *ms = (d); return true; } while (0)

/* The next tone of the picture: the lead and VIS header, then each line as a
 * list of parts. A colour scan is SSTV_W tones. */
static bool next_tone(sstv_enc_t *e, float *hz, double *ms)
{
    const sstv_modedef_t *m = &sstv_modes[e->mode];
    const bool martin = e->mode == SSTV_M1 || e->mode == SSTV_M2;
    const bool scottie = e->mode == SSTV_S1 || e->mode == SSTV_S2;

    if (e->head < 15) {
        const int h = e->head++;
        if (h == 0) TONE(1900, SSTV_ENC_LEAD_MS);
        if (h == 1) TONE(1900, 300);
        if (h == 2) TONE(1200, 10);
        if (h == 3) TONE(1900, 300);
        if (h == 4) TONE(1200, 30);                        // start bit
        if (h < 12) TONE(m->vis >> (h - 5) & 1 ? 1100 : 1300, 30);
        if (h == 12) {                                     // even parity
            int ones = 0;
            for (int i = 0; i < 7; i++) ones += m->vis >> i & 1;
            TONE(ones & 1 ? 1100 : 1300, 30);
        }
        if (h == 13) TONE(1200, 30);                       // stop bit
        if (scottie) TONE(1200, 9);
    }
    if (e->line >= e->lines) {
        if (e->line++ == e->lines) TONE(1900, 100);
        return false;
    }

    // -1 in ch: a plain tone of dur ms at f
    float f = 1500, dur = 0.572f;
    int ch = -1, parts;
    const int p = e->part;
    if (martin) {                       // sync, porch, G, B, R
        parts = 8;
        if (p == 0) { f = 1200; dur = 4.862f; }
        else if (p == 2 || p == 4 || p == 6) { ch = p == 2 ? 1 : p == 4 ? 2 : 0; dur = m->scan_ms; }
    } else if (scottie) {               // G, B, sync, R
        parts = 7;
        dur = 1.5f;
        if (p == 1 || p == 3 || p == 6) { ch = p == 1 ? 1 : p == 3 ? 2 : 0; dur = m->scan_ms; }
        else if (p == 4) { f = 1200; dur = 9; }
    } else {                            // Robot 36: Y, then R-Y or B-Y
        parts = 6;
        if (p == 0) { f = 1200; dur = 9; }
        else if (p == 1) dur = 3;
        else if (p == 2) { ch = 3; dur = 88; }
        else if (p == 3) { f = e->line & 1 ? 2300 : 1500; dur = 4.5f; }
        else if (p == 4) { f = 1900; dur = 1.5f; }
        else { ch = 4; dur = 44; }
    }

    if (ch >= 0) {
        const uint8_t *px = e->rgb + 3 * ((size_t)e->line * SSTV_W + e->x);
        f = video(ch < 3 ? px[ch] : yuv(px, ch == 4, e->line));
        dur /= SSTV_W;
        if (++e->x < SSTV_W) TONE(f, dur);
        e->x = 0;
    }
    if (++e->part >= parts) { e->part = 0; e->line++; }
    TONE(f, dur);
}

int sstv_enc_fill(sstv_enc_t *e, float *out, int n)
{
    const double dt = 1000.0 / e->rate;
    int i = 0;
    while (i < n && !e->done) {
        if (e->t >= e->end) {           // the ends add up: no drift
            double ms;
            if (!next_tone(e, &e->hz, &ms)) { e->done = true; break; }
            e->end += ms;
            continue;
        }
        out[i++] = sinf(e->phase);
        e->phase += 6.28318531f * e->hz / e->rate;
        if (e->phase > 6.28318531f) e->phase -= 6.28318531f;
        e->t += dt;
    }
    return i;
}

/* ---- the card ------------------------------------------------------------ */

// 5x7, one byte per column, bit 0 at the top.
static const uint8_t F_DIGIT[10][5] = {
    {0x3E,0x51,0x49,0x45,0x3E}, {0x00,0x42,0x7F,0x40,0x00}, {0x42,0x61,0x51,0x49,0x46},
    {0x21,0x41,0x45,0x4B,0x31}, {0x18,0x14,0x12,0x7F,0x10}, {0x27,0x45,0x45,0x45,0x39},
    {0x3C,0x4A,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03}, {0x36,0x49,0x49,0x49,0x36},
    {0x06,0x49,0x49,0x29,0x1E},
};
static const uint8_t F_ALPHA[26][5] = {
    {0x7E,0x11,0x11,0x11,0x7E}, {0x7F,0x49,0x49,0x49,0x36}, {0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C}, {0x7F,0x49,0x49,0x49,0x41}, {0x7F,0x09,0x09,0x09,0x01},
    {0x3E,0x41,0x49,0x49,0x7A}, {0x7F,0x08,0x08,0x08,0x7F}, {0x00,0x41,0x7F,0x41,0x00},
    {0x20,0x40,0x41,0x3F,0x01}, {0x7F,0x08,0x14,0x22,0x41}, {0x7F,0x40,0x40,0x40,0x40},
    {0x7F,0x02,0x0C,0x02,0x7F}, {0x7F,0x04,0x08,0x10,0x7F}, {0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06}, {0x3E,0x41,0x51,0x21,0x5E}, {0x7F,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31}, {0x01,0x01,0x7F,0x01,0x01}, {0x3F,0x40,0x40,0x40,0x3F},
    {0x1F,0x20,0x40,0x20,0x1F}, {0x3F,0x40,0x38,0x40,0x3F}, {0x63,0x14,0x08,0x14,0x63},
    {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43},
};
static const uint8_t F_SLASH[5] = {0x20,0x10,0x08,0x04,0x02}, F_PLUS[5] = {0x08,0x08,0x3E,0x08,0x08},
                     F_DASH[5] = {0x08,0x08,0x08,0x08,0x08};

static void fill(uint8_t *rgb, int lines, int x0, int y0, int w, int h, uint32_t col)
{
    for (int y = y0; y < y0 + h && y < lines; y++)
        for (int x = x0; x < x0 + w && x < SSTV_W; x++) {
            uint8_t *p = rgb + 3 * ((size_t)y * SSTV_W + x);
            p[0] = col >> 16;
            p[1] = col >> 8;
            p[2] = col;
        }
}

// Centred, no wider than the picture.
static void text(uint8_t *rgb, int lines, int y, int scale, uint32_t col, const char *s)
{
    const int len = (int)strlen(s);
    while (scale > 1 && len * 6 * scale > SSTV_W - 8) scale--;
    int x = (SSTV_W - len * 6 * scale + scale) / 2;
    for (int i = 0; i < len; i++, x += 6 * scale) {
        char c = s[i];
        if (c >= 'a' && c <= 'z') c -= 32;
        const uint8_t *g = c >= '0' && c <= '9' ? F_DIGIT[c - '0'] :
                           c >= 'A' && c <= 'Z' ? F_ALPHA[c - 'A'] :
                           c == '/' ? F_SLASH : c == '+' ? F_PLUS : c == '-' ? F_DASH : 0;
        if (!g) continue;
        for (int cx = 0; cx < 5; cx++)
            for (int cy = 0; cy < 7; cy++)
                if (g[cx] >> cy & 1)
                    fill(rgb, lines, x + cx * scale, y + cy * scale, scale, scale, col);
    }
}

void sstv_card_stamp(uint8_t *rgb, int lines, const char *call)
{
    fill(rgb, lines, 0, lines - 20, SSTV_W, 20, 0x000000);
    text(rgb, lines, lines - 17, 2, 0xFFFFFF, call);
}

void sstv_card_draw(uint8_t *rgb, int lines, const char *call, const char *grid)
{
    static const uint32_t bars[8] = { 0xFFFFFF, 0xFFFF00, 0x00FFFF, 0x00FF00,
                                      0xFF00FF, 0xFF0000, 0x0000FF, 0x000000 };
    fill(rgb, lines, 0, 0, SSTV_W, lines, 0x102850);
    for (int i = 0; i < 8; i++) fill(rgb, lines, 40 * i, 0, 40, 28, bars[i]);
    text(rgb, lines, 42, 5, 0xFFE040, "CQ SSTV");
    text(rgb, lines, 96, 8, 0xFFFFFF, call);
    text(rgb, lines, 166, 4, 0x60E0A0, grid);
    text(rgb, lines, 204, 2, 0xC0D0E0, "TAB5 + QMX");
    for (int i = 0; i < 16; i++) fill(rgb, lines, 20 * i, lines - 14, 20, 14, (uint32_t)(i * 17) * 0x010101u);
}
