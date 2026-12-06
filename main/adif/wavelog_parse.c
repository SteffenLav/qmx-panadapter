// Streaming reader for Wavelog's get_contacts_adif reply - see wavelog_parse.h.
//
// A small JSON tokenizer, not a general parser: it tracks depth, whether each
// container is an object or an array, and whether the next token is a key or
// a value. It understands exactly three places in the reply:
//   depth 1 keys  status / reason / message   kept for the operator
//                 adif                        a string, streamed un-escaped
//                 qsos                        an array of flat row objects
//   depth 3 keys  inside a qsos row           written out as ADIF fields
// Everything else is skipped without being stored.
#include "wavelog_parse.h"

#include <string.h>

enum { ROLE_NONE = 0, ROLE_TOP, ROLE_ADIF, ROLE_FIELD };

#define MAX_DEPTH 32


static void flush(wavelog_parse_t *p)
{
    if (p->olen && p->sink) p->sink(p->ctx, p->out, (size_t)p->olen);
    p->olen = 0;
}

static void out_char(wavelog_parse_t *p, char c)
{
    if (p->olen == (int)sizeof p->out) flush(p);
    p->out[p->olen++] = c;
}

static void out_text(wavelog_parse_t *p, const char *s, int n)
{
    for (int i = 0; i < n; i++) out_char(p, s[i]);
}

static void rec_text(wavelog_parse_t *p, const char *s, int n)
{
    if (p->rlen + n > (int)sizeof p->rec) return;   // a row over 512 bytes loses its tail
    memcpy(p->rec + p->rlen, s, (size_t)n);
    p->rlen += n;
}

static void rec_field(wavelog_parse_t *p)
{
    if (p->vtrunc || p->vlen == 0 || p->klen == 0) return;
    // ADIF tag names are letters, digits and '_'; anything else is not a field.
    for (int i = 0; i < p->klen; i++) {
        char c = p->key[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
            return;
    }
    char hdr[40];
    int h = 0;
    hdr[h++] = '<';
    memcpy(hdr + h, p->key, (size_t)p->klen);
    h += p->klen;
    hdr[h++] = ':';
    int v = p->vlen;
    char num[4];
    int nn = 0;
    do { num[nn++] = (char)('0' + v % 10); v /= 10; } while (v && nn < 3);
    while (nn) hdr[h++] = num[--nn];
    hdr[h++] = '>';
    rec_text(p, hdr, h);
    rec_text(p, p->val, p->vlen);
}

static void value_char(wavelog_parse_t *p, char c)
{
    switch (p->role) {
    case ROLE_ADIF:
        if (p->str) out_char(p, c);   // "adif":null is a scalar - never text
        break;
    case ROLE_TOP:
    case ROLE_FIELD:
        if (p->vlen < (int)sizeof p->val - 1) p->val[p->vlen++] = c;
        else p->vtrunc = true;
        break;
    default:
        break;
    }
}

static void str_char(wavelog_parse_t *p, char c)
{
    if (p->str == 1) {
        if (p->klen < (int)sizeof p->key - 1) p->key[p->klen++] = c;
    } else {
        value_char(p, c);
    }
}

// A \uXXXX escape, written back as the UTF-8 bytes it stands for. NOT '?':
// PHP's json_encode escapes every non-ASCII character, while the ADIF inside
// counts its field lengths in UTF-8 BYTES - "<NAME:6>Søren" - so one byte
// short would make the length swallow the next '<' and wreck the following
// field. A pair 😀 is one 4-byte character.
static void utf8_out(wavelog_parse_t *p, unsigned cp)
{
    if (cp < 0x80) { str_char(p, (char)cp); return; }
    if (cp < 0x800) {
        str_char(p, (char)(0xC0 | (cp >> 6)));
    } else if (cp < 0x10000) {
        str_char(p, (char)(0xE0 | (cp >> 12)));
        str_char(p, (char)(0x80 | ((cp >> 6) & 0x3F)));
    } else {
        str_char(p, (char)(0xF0 | (cp >> 18)));
        str_char(p, (char)(0x80 | ((cp >> 12) & 0x3F)));
        str_char(p, (char)(0x80 | ((cp >> 6) & 0x3F)));
    }
    str_char(p, (char)(0x80 | (cp & 0x3F)));
}

static void str_code(wavelog_parse_t *p, unsigned u)
{
    if (u >= 0xD800 && u <= 0xDBFF) {          // high half: wait for the low
        if (p->hs) utf8_out(p, 0xFFFD);
        p->hs = u;
        return;
    }
    if (u >= 0xDC00 && u <= 0xDFFF) {
        if (p->hs) utf8_out(p, 0x10000 + ((p->hs - 0xD800) << 10) + (u - 0xDC00));
        else       utf8_out(p, 0xFFFD);
        p->hs = 0;
        return;
    }
    if (p->hs) { utf8_out(p, 0xFFFD); p->hs = 0; }
    utf8_out(p, u);
}

static bool in_array(const wavelog_parse_t *p)
{
    return p->depth > 0 && p->depth <= MAX_DEPTH && (p->arr >> (p->depth - 1)) & 1u;
}

// A value begins: decide what it is for from the key that named it.
static void value_begin(wavelog_parse_t *p)
{
    p->role = ROLE_NONE;
    p->vlen = 0;
    p->vtrunc = false;
    if (in_array(p)) return;                 // array elements carry no key
    p->key[p->klen] = '\0';
    if (p->depth == 1) {
        if (!strcmp(p->key, "status") || !strcmp(p->key, "reason") || !strcmp(p->key, "message"))
            p->role = ROLE_TOP;
        else if (!strcmp(p->key, "adif"))
            p->role = ROLE_ADIF;
    } else if (p->depth == 3 && p->in_qsos == 2) {
        p->role = ROLE_FIELD;
    }
}

// A scalar or string value ended.
static void value_end(wavelog_parse_t *p, bool is_string)
{
    p->val[p->vlen] = '\0';
    if (p->role == ROLE_TOP) {
        if (!strcmp(p->key, "status")) {
            strncpy(p->status, p->val, sizeof p->status - 1);
            p->status[sizeof p->status - 1] = '\0';
        } else if (!strcmp(p->key, "reason") || !p->reason[0]) {
            // reason wins over message: it is the failure text.
            strncpy(p->reason, p->val, sizeof p->reason - 1);
            p->reason[sizeof p->reason - 1] = '\0';
        }
    } else if (p->role == ROLE_ADIF) {
        if (is_string) { p->saw_adif = true; out_char(p, '\n'); }
    } else if (p->role == ROLE_FIELD) {
        // null, true and false are not field values; a number is.
        if (is_string || !(p->vlen && (p->val[0] == 'n' || p->val[0] == 't' || p->val[0] == 'f')))
            rec_field(p);
    }
    p->role = ROLE_NONE;
    p->after_colon = false;
}

void wavelog_parse_begin(wavelog_parse_t *p, wavelog_sink_fn sink, void *ctx)
{
    memset(p, 0, sizeof *p);
    p->sink = sink;
    p->ctx = ctx;
}


static void open_container(wavelog_parse_t *p, bool array)
{
    if (p->depth >= MAX_DEPTH) { p->bad = true; return; }
    bool was_value = p->after_colon || in_array(p);
    if (p->depth == 1 && was_value && !in_array(p)) {
        p->key[p->klen] = '\0';
        if (array && !strcmp(p->key, "qsos")) { p->in_qsos = 2; p->saw_qsos = true; }
    }
    p->depth++;
    if (array) p->arr |= 1u << (p->depth - 1);
    else       p->arr &= ~(1u << (p->depth - 1));
    if (p->depth == 3 && p->in_qsos == 2 && !array) p->rlen = 0;   // a row starts
    p->after_colon = false;
    p->klen = 0;
}

static void close_container(wavelog_parse_t *p)
{
    if (p->depth <= 0) { p->bad = true; return; }
    if (p->depth == 3 && p->in_qsos == 2 && !in_array(p)) {
        if (p->rlen) {
            rec_text(p, "<EOR>\n", 6);
            out_text(p, p->rec, p->rlen);
        }
        p->rows++;
        p->rlen = 0;
    }
    if (p->depth == 2 && p->in_qsos == 2) p->in_qsos = 0;
    p->depth--;
    p->after_colon = false;
}

void wavelog_parse_feed(wavelog_parse_t *p, const char *data, size_t n)
{
    for (size_t i = 0; i < n && !p->bad; i++) {
        char c = data[i];
        if (p->str) {
            if (p->esc == 1) {
                p->esc = 0;
                switch (c) {
                case 'n': str_char(p, '\n'); break;
                case 'r': str_char(p, '\r'); break;
                case 't': str_char(p, '\t'); break;
                case 'b': case 'f': break;
                case 'u': p->esc = 2; p->u = 0; break;
                default:  str_char(p, c); break;   // " \ /
                }
            } else if (p->esc >= 2) {
                unsigned d = (c >= '0' && c <= '9') ? (unsigned)(c - '0')
                           : (c >= 'a' && c <= 'f') ? (unsigned)(c - 'a' + 10)
                           : (c >= 'A' && c <= 'F') ? (unsigned)(c - 'A' + 10) : 16u;
                if (d == 16) { p->bad = true; break; }
                p->u = (p->u << 4) | d;
                if (++p->esc == 6) {
                    p->esc = 0;
                    str_code(p, p->u);
                }
            } else if (c == '\\') {
                p->esc = 1;
            } else if (c == '"') {
                if (p->str == 1) {
                    p->key[p->klen] = '\0';
                    p->str = 0;
                } else {
                    p->str = 0;
                    value_end(p, true);
                }
            } else {
                str_char(p, c);
            }
            continue;
        }
        if (p->scalar) {
            if (c == ',' || c == '}' || c == ']' || c == ' ' || c == '\n' || c == '\r' || c == '\t') {
                p->scalar = false;
                value_end(p, false);
            } else {
                value_char(p, c);
                continue;
            }
        }
        switch (c) {
        case ' ': case '\n': case '\r': case '\t':
            break;
        case '{':
            open_container(p, false);
            break;
        case '[':
            if (p->depth == 0) { p->bad = true; break; }
            open_container(p, true);
            break;
        case '}': case ']':
            close_container(p);
            break;
        case ':':
            p->after_colon = true;
            break;
        case ',':
            p->after_colon = false;
            p->klen = 0;
            break;
        case '"':
            if (p->depth == 0) { p->bad = true; break; }
            if (p->after_colon || in_array(p)) { value_begin(p); p->str = 2; }
            else { p->klen = 0; p->str = 1; }
            break;
        default:
            if (p->depth == 0) { p->bad = true; break; }
            value_begin(p);
            p->scalar = true;
            value_char(p, c);
            break;
        }
    }
}

bool wavelog_parse_end(wavelog_parse_t *p)
{
    if (p->scalar) { p->scalar = false; value_end(p, false); }
    flush(p);
    return !p->bad && p->depth == 0 && !p->str && p->status[0];
}
