/* ft8_piece_hash_test - the piece path resolves a hashed call from the table
 * it is given (wsx_piece_set_hash, 10ad2085).
 *
 * On air 2026-12-06 the piece pass decoded 'OZ1LAV <...> R-09' while the base
 * pass of the next slot decoded 'OZ1LAV <EO210WLP> R-09': piece_setup() reset
 * hash_if to NULL. This encodes that message (i3=1, EO210WLP as a 22-bit hash),
 * synthesises one slot, and decodes it through wsx_piece_try three ways:
 *   1. table seeded with EO210WLP, given via wsx_piece_set_hash -> <EO210WLP>
 *   2. no wsx_piece_set_hash call (the pre-fix path)            -> <...>
 *   3. an empty table                                            -> <...>
 * Case 2 is the control: if it also printed the call, the test would prove
 * nothing about the fix.
 *
 * gcc -O2 -DFT8_DECODER_WSJTX -o ph.exe test/ft8_piece_hash_test.c main/ft8_wsjtx.c
 *   components/ft8_lib/ft8/{decode,encode,ldpc,text,message,crc,constants,js8_codec,
 *   js8_tables}.c components/ft8_lib/common/monitor.c components/ft8_lib/fft/kiss_fft{,r}.c
 *   -Imain -Icomponents/ft8_lib -Icomponents/ft8_lib/ft8 -Icomponents/ft8_lib/common
 *   -Icomponents/ft8_lib/fft -lm
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ft8/encode.h"
#include "ft8/message.h"
#include "ft8_wsjtx.h"

#define SR 12000
#define NSPS 1920          /* FT8 samples per symbol at 12 kS/s */
#define F0 1500.0f
#define T0 0.5f            /* signal start, s; WSJT-X DT = T0 - 0.5 */

/* A plain table, enough for one test. */
static struct { char call[12]; uint32_t n22; } tab[16];
static int ntab;

static void save_hash(const char* call, uint32_t n22)
{
    for (int i = 0; i < ntab; i++)
        if (tab[i].n22 == n22) { strncpy(tab[i].call, call, 11); return; }
    if (ntab < 16) { strncpy(tab[ntab].call, call, 11); tab[ntab++].n22 = n22; }
}

static bool lookup_hash(ftx_callsign_hash_type_t type, uint32_t h, char* call)
{
    int shift = type == FTX_CALLSIGN_HASH_22_BITS ? 0 : type == FTX_CALLSIGN_HASH_12_BITS ? 10 : 12;
    for (int i = 0; i < ntab; i++)
        if ((tab[i].n22 >> shift) == h) { strcpy(call, tab[i].call); return true; }
    return false;
}

static ftx_callsign_hash_interface_t hif = { lookup_hash, save_hash };

static int16_t iwave[WSX_NMAX];

static void synth(const uint8_t* tones)
{
    static float x[WSX_NMAX];
    memset(x, 0, sizeof x);
    double ph = 0;
    int s0 = (int)(T0 * SR);
    for (int k = 0; k < 79; k++)
        for (int j = 0; j < NSPS; j++) {
            int i = s0 + k * NSPS + j;
            if (i >= WSX_NMAX) break;
            ph += 2 * M_PI * (F0 + 6.25 * tones[k]) / SR;
            x[i] = (float)sin(ph);
        }
    srand(1);
    for (int i = 0; i < WSX_NMAX; i++) {   /* white noise, signal well above it */
        float u1 = (rand() + 1.0f) / (RAND_MAX + 1.0f), u2 = (rand() + 1.0f) / (RAND_MAX + 1.0f);
        x[i] += 0.3f * sqrtf(-2 * logf(u1)) * cosf(2 * (float)M_PI * u2);
    }
    for (int i = 0; i < WSX_NMAX; i++) iwave[i] = (int16_t)(x[i] * 8000.0f);
}

/* mode: 0 = seeded table set, 1 = no set_hash call, 2 = empty table set */
static int run(int mode, char* out)
{
    wsx_piece_begin(iwave, 0, 2);
    if (mode != 1) wsx_piece_set_hash(&hif);
    float fo, dto;
    int ok = wsx_piece_try(F0, T0 - 0.5f, 1, out, &fo, &dto);
    wsx_piece_end();
    return ok;
}

int main(void)
{
    /* encode_std with the bare call: pack28 sends a nonstandard call as its
     * 22-bit hash and saves it, which seeds the table. ftx_message_encode()
     * does not take the "<...>" notation. */
    const char* text = "OZ1LAV EO210WLP R-09";
    ftx_message_t msg;
    if (ftx_message_encode_std(&msg, &hif, "OZ1LAV", "EO210WLP", "R-09") != FTX_MESSAGE_RC_OK) {
        printf("FAIL encode '%s'\n", text);
        return 2;
    }
    uint8_t tones[79];
    ft8_encode(msg.payload, tones);
    synth(tones);

    struct { int mode; const char* name; const char* want; int seed; } c[] = {
        { 0, "seeded table set", "OZ1LAV <EO210WLP> R-09", 1 },
        { 1, "no set_hash (pre-fix)", "OZ1LAV <...> R-09", 1 },
        { 2, "empty table set", "OZ1LAV <...> R-09", 0 },
    };
    int fails = 0;
    int nseed = ntab;
    for (int i = 0; i < 3; i++) {
        ntab = c[i].seed ? nseed : 0;
        char out[64] = "";
        int ok = run(c[i].mode, out);
        int pass = ok && strcmp(out, c[i].want) == 0;
        printf("%s  %-22s decoded=%d '%s' (want '%s')\n", pass ? "PASS" : "FAIL", c[i].name, ok, out, c[i].want);
        fails += !pass;
    }
    printf("%s\n", fails ? "FAILED" : "ALL PASS");
    return fails != 0;
}
