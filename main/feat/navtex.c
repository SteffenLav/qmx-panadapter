#include "navtex.h"
#include <math.h>
#include <string.h>

#define PI_F      3.14159265f
#define ALPHA     0x0F            // phasing 1, in the repeat (RX) place
#define BETA      0x33
#define RPT       0x66            // phasing 2, in the first (DX) place
#define LTRS      0x5A
#define FIGS      0x36
#define LOOK      24              // characters used to find sync

// CCIR 476 code -> letter, figure. 0 = no printable character.
static const struct { uint8_t code; char let, fig; } TABLE[] = {
    {0x17,'J',0},  {0x1B,'F','!'}, {0x1D,'C',':'}, {0x1E,'K','('}, {0x27,'W','2'},
    {0x2B,'Y','6'},{0x2D,'P','0'}, {0x2E,'Q','1'}, {0x35,'G','&'}, {0x39,'M','.'},
    {0x3A,'X','/'},{0x3C,'V','='}, {0x47,'A','-'}, {0x4B,'S','\''},{0x4D,'I','8'},
    {0x4E,'U','7'},{0x53,'D',0},   {0x55,'R','4'}, {0x56,'E','3'}, {0x59,'N',','},
    {0x5C,' ',' '},{0x63,'Z','+'}, {0x65,'L',')'}, {0x69,'H',0},   {0x6C,'\n','\n'},
    {0x71,'O','9'},{0x72,'B','?'}, {0x74,'T','5'},
};

bool navtex_init(navtex_t *n, int fs_hz, float centre_hz)
{
    if (fs_hz < 2000 || fs_hz > NAVTEX_MAX_FS) return false;
    memset(n, 0, sizeof *n);
    n->fs = (float)fs_hz;
    n->len = fs_hz / 100;
    float a = -2 * PI_F * centre_hz / n->fs, b = -2 * PI_F * 85.0f / n->fs;
    n->step_re = cosf(a); n->step_im = sinf(a); n->osc_re = 1;
    n->d_re = cosf(b);    n->d_im = sinf(b);    n->t_re = 1;
    return true;
}

static void rotate(float *re, float *im, float cr, float ci)
{
    float r = *re * cr - *im * ci;
    *im = *re * ci + *im * cr;
    *re = r;
}

// The 7 bits that ended 'back' bits ago; the first one sent is bit 0.
static int code_at(const navtex_t *n, uint32_t back, bool inv)
{
    int code = 0;
    for (int i = 0; i < 7; i++) {
        float s = n->hist[(n->nbits - 1 - back - (6 - i)) % NAVTEX_HIST];
        if ((s > 0) != inv) code |= 1 << i;
    }
    return code;
}

static int ones(int c) { int k = 0; for (; c; c &= c - 1) k++; return k; }

static void find_sync(navtex_t *n)
{
    int best = 0, b_off = 0, b_par = 0; bool b_inv = false;
    if (n->nbits < 7 * (LOOK + 6)) return;
    for (int inv = 0; inv < 2; inv++) {
        for (int back = 0; back < 7; back++) {
            int valid = 0, par[2] = { 0, 0 };
            for (int k = 0; k < LOOK; k++) {          // k = 0 is the newest
                int c = code_at(n, back + 7 * k, inv);
                if (ones(c) != 4) continue;
                valid++;
                // place number, counted the same way for every call
                int place = (int)(((n->nbits - back) / 7 - k) & 1);
                if (c == RPT) par[place] += 1;        // RPT sits in DX
                if (c == ALPHA) par[!place] += 1;     // ALPHA sits in RX
                // c as the repeat of the one five places earlier
                if (c != ALPHA && c != RPT && k + 5 < LOOK + 6 &&
                    c == code_at(n, back + 7 * (k + 5), inv)) par[!place] += 2;
            }
            int p = par[1] > par[0];
            int score = valid * 4 + par[p];
            if (valid >= LOOK - 4 && par[p] >= 6 && score > best) {
                best = score; b_off = (int)((n->nbits - back) % 7); b_par = p; b_inv = inv;
            }
        }
    }
    if (best) {
        n->synced = true;
        n->offset = b_off;
        n->parity = b_par;
        n->inverted = b_inv;
        n->figures = false;
        n->bad = 0;
    }
}

static void emit(navtex_t *n, int code, navtex_char_cb_t cb, void *user)
{
    if (code == LTRS) { n->figures = false; return; }
    if (code == FIGS) { n->figures = true; return; }
    for (unsigned i = 0; i < sizeof TABLE / sizeof TABLE[0]; i++) {
        if (TABLE[i].code != code) continue;
        char c = n->figures ? TABLE[i].fig : TABLE[i].let;
        if (c && cb) cb(c, user);
        return;
    }
}

// A repeat has just arrived: join it with the first copy, five places back.
static void character(navtex_t *n, navtex_char_cb_t cb, void *user)
{
    uint32_t place = n->nbits / 7;
    int c = code_at(n, 0, n->inverted);
    n->bad = ones(c) == 4 ? (n->bad > 0 ? n->bad - 1 : 0) : n->bad + 3;
    if (n->bad > 30) { n->synced = false; return; }
    if ((int)(place & 1) == n->parity) return;       // a first copy: wait

    float soft[7];
    int dx = code_at(n, 35, n->inverted), rx = c, hard = 0;
    for (int i = 0; i < 7; i++) {
        float a = n->hist[(n->nbits - 1 - (6 - i)) % NAVTEX_HIST];
        float b = n->hist[(n->nbits - 1 - 35 - (6 - i)) % NAVTEX_HIST];
        soft[i] = n->inverted ? -(a + b) : a + b;
        if (soft[i] > 0) hard++;
    }
    if (hard != 4 && ones(dx) != 4 && ones(rx) != 4) {
        if (cb) cb('*', user);
        return;
    }
    // The likeliest code with four ones: the four strongest of the seven.
    int code = 0;
    for (int k = 0; k < 4; k++) {
        int top = -1;
        for (int i = 0; i < 7; i++)
            if (!(code & (1 << i)) && (top < 0 || soft[i] > soft[top])) top = i;
        code |= 1 << top;
    }
    if (code != ALPHA && code != BETA && code != RPT) emit(n, code, cb, user);
}

static void bit(navtex_t *n, float soft, navtex_char_cb_t cb, void *user)
{
    n->hist[n->nbits % NAVTEX_HIST] = soft;
    n->nbits++;
    if (!n->synced) find_sync(n);
    else if ((int)(n->nbits % 7) == n->offset) character(n, cb, user);
}

void navtex_feed(navtex_t *n, const float *re, const float *im, int len,
                 navtex_char_cb_t cb, void *user)
{
    for (int i = 0; i < len; i++) {
        float xr = re[i], xi = im ? im[i] : 0.0f;
        rotate(&xr, &xi, n->osc_re, n->osc_im);
        rotate(&n->osc_re, &n->osc_im, n->step_re, n->step_im);
        // mark (+85 Hz) and space (-85 Hz), summed over the last bit
        float mr = xr, mi = xi, sr = xr, si = xi;
        rotate(&mr, &mi, n->t_re, n->t_im);
        rotate(&sr, &si, n->t_re, -n->t_im);
        rotate(&n->t_re, &n->t_im, n->d_re, n->d_im);
        int p = n->pos;
        n->sum_mre += mr - n->mre[p]; n->mre[p] = mr;
        n->sum_mim += mi - n->mim[p]; n->mim[p] = mi;
        n->sum_sre += sr - n->sre[p]; n->sre[p] = sr;
        n->sum_sim += si - n->sim[p]; n->sim[p] = si;
        if (++n->pos >= n->len) {
            n->pos = 0;
            // add up again once a bit, so rounding cannot pile up
            n->sum_mre = n->sum_mim = n->sum_sre = n->sum_sim = 0;
            for (int k = 0; k < n->len; k++) {
                n->sum_mre += n->mre[k]; n->sum_mim += n->mim[k];
                n->sum_sre += n->sre[k]; n->sum_sim += n->sim[k];
            }
        }
        if (++n->renorm >= 1024) {
            n->renorm = 0;
            float g = 1 / sqrtf(n->osc_re * n->osc_re + n->osc_im * n->osc_im);
            n->osc_re *= g; n->osc_im *= g;
            g = 1 / sqrtf(n->t_re * n->t_re + n->t_im * n->t_im);
            n->t_re *= g; n->t_im *= g;
        }

        float m = sqrtf(n->sum_mre * n->sum_mre + n->sum_mim * n->sum_mim);
        float s = sqrtf(n->sum_sre * n->sum_sre + n->sum_sim * n->sum_sim);
        float soft = m + s > 1e-9f ? (m - s) / (m + s) : 0;
        // A tone change is half a bit away from the moment to sample.
        if ((soft > 0) != (n->last_soft > 0)) n->phase -= 0.1f * (n->phase - 0.5f);
        n->last_soft = soft;
        n->phase += 100.0f / n->fs;
        if (n->phase >= 1.0f) {
            n->phase -= 1.0f;
            bit(n, soft, cb, user);
        }
    }
}
