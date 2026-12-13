/* F01: see wsjtx_msg.h. All integers big-endian (Qt QDataStream). A utf8 field
 * is a quint32 length and the bytes, no terminator. */
#include "wsjtx_msg.h"
#include <stdio.h>
#include <string.h>

#define WSJTX_MAGIC  0xadbccbdaUL
#define WSJTX_SCHEMA 2

typedef struct { uint8_t *p; size_t len, cap; int bad; } out_t;

static void put(out_t *o, const void *d, size_t n)
{
    if (o->bad || n > o->cap - o->len) { o->bad = 1; return; }
    memcpy(o->p + o->len, d, n);
    o->len += n;
}
static void put_be(out_t *o, uint64_t v, int bytes)
{
    uint8_t b[8];
    for (int i = 0; i < bytes; i++) b[i] = (uint8_t)(v >> (8 * (bytes - 1 - i)));
    put(o, b, (size_t)bytes);
}
static void put_u8(out_t *o, uint8_t v)   { put_be(o, v, 1); }
static void put_u32(out_t *o, uint32_t v) { put_be(o, v, 4); }
static void put_u64(out_t *o, uint64_t v) { put_be(o, v, 8); }
static void put_str(out_t *o, const char *s)
{
    size_t n = s ? strlen(s) : 0;
    put_u32(o, (uint32_t)n);
    put(o, s, n);
}
static out_t begin(uint8_t *buf, size_t cap, uint32_t type)
{
    out_t o = { buf, 0, cap, 0 };
    put_u32(&o, WSJTX_MAGIC);
    put_u32(&o, WSJTX_SCHEMA);
    put_u32(&o, type);
    put_str(&o, WSJTX_ID);
    return o;
}
static size_t end(const out_t *o) { return o->bad ? 0 : o->len; }

size_t wsjtx_msg_heartbeat(uint8_t *buf, size_t cap, const char *version)
{
    out_t o = begin(buf, cap, 0);
    put_u32(&o, WSJTX_SCHEMA);
    put_str(&o, version);
    put_str(&o, "");
    return end(&o);
}

size_t wsjtx_msg_status(uint8_t *buf, size_t cap, uint64_t dial_hz, const char *mode,
                        const char *de_call, const char *de_grid)
{
    out_t o = begin(buf, cap, 1);
    put_u64(&o, dial_hz);
    put_str(&o, mode);
    put_str(&o, "");             /* DX call */
    put_str(&o, "");             /* report */
    put_str(&o, mode);           /* TX mode */
    put_u8(&o, 0);               /* TX enabled */
    put_u8(&o, 0);               /* transmitting */
    put_u8(&o, 0);               /* decoding */
    put_u32(&o, 1500);           /* RX DF */
    put_u32(&o, 1500);           /* TX DF */
    put_str(&o, de_call);
    put_str(&o, de_grid);
    put_str(&o, "");             /* DX grid */
    put_u8(&o, 0);               /* TX watchdog */
    put_str(&o, "");             /* sub-mode */
    put_u8(&o, 0);               /* fast mode */
    put_u8(&o, 0);               /* special operation */
    put_u32(&o, 0xffffffffUL);   /* frequency tolerance: n/a */
    put_u32(&o, 0xffffffffUL);   /* T/R period: n/a */
    put_str(&o, "Default");
    put_str(&o, "");             /* TX message */
    return end(&o);
}

size_t wsjtx_msg_decode(uint8_t *buf, size_t cap, uint32_t ms_of_day, int snr_db,
                        double dt_s, uint32_t df_hz, const char *mode, const char *text)
{
    out_t o = begin(buf, cap, 2);
    uint64_t dt_bits;
    memcpy(&dt_bits, &dt_s, sizeof dt_bits);
    put_u8(&o, 1);               /* new decode */
    put_u32(&o, ms_of_day);
    put_u32(&o, (uint32_t)snr_db);
    put_u64(&o, dt_bits);
    put_u32(&o, df_hz);
    put_str(&o, mode);           /* "~" FT8, "+" FT4 */
    put_str(&o, text);
    put_u8(&o, 0);               /* low confidence */
    put_u8(&o, 0);               /* off air */
    return end(&o);
}

size_t wsjtx_msg_logged_adif(uint8_t *buf, size_t cap, const char *record)
{
    char adif[640];
    int n = snprintf(adif, sizeof adif,
                     "\n<adif_ver:5>3.1.0\n<programid:14>" WSJTX_ID "\n<EOH>\n%s", record);
    if (n < 0 || (size_t)n >= sizeof adif) return 0;
    out_t o = begin(buf, cap, 12);
    put_str(&o, adif);
    return end(&o);
}
