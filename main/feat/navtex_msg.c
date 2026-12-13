// F09: see navtex_msg.h.
#include "navtex_msg.h"

#include <ctype.h>
#include <string.h>

static navtex_msg_t *slot(navtex_log_t *l) { return &l->m[l->done % (NAVTEX_MSG_KEEP + 1)]; }

static void close_msg(navtex_log_t *l, bool complete)
{
    navtex_msg_t *m = slot(l);
    l->open = false;
    while (m->len && (m->text[m->len - 1] == '\n' || m->text[m->len - 1] == ' ')) m->len--;
    m->text[m->len] = '\0';
    if (!m->len && !complete) return;       // a header and nothing else
    m->complete = complete;
    __atomic_store_n(&l->done, l->done + 1, __ATOMIC_RELEASE);
}

// '*' is a character the decoder could not repair; it must not lose a message.
static bool id_ok(const char *id)
{
    for (int i = 0; i < 4; i++) {
        unsigned char c = (unsigned char)id[i];
        if (c != '*' && !(i < 2 ? isalpha(c) : isdigit(c))) return false;
    }
    return true;
}

void navtex_msg_feed(navtex_log_t *l, char c)
{
    if (c == '\r') return;
    size_t n = strlen(l->tail);
    if (n == sizeof l->tail - 1) { memmove(l->tail, l->tail + 1, n - 1); n--; }
    l->tail[n] = c;
    l->tail[n + 1] = '\0';
    n++;

    if (n >= 9 && memcmp(l->tail + n - 9, "ZCZC ", 5) == 0 && id_ok(l->tail + n - 4)) {
        if (l->open) {                      // the last one lost its NNNN
            navtex_msg_t *old = slot(l);
            old->len = old->len >= 8 ? old->len - 8 : 0;   // "ZCZC B1B2B3"
            close_msg(l, false);
        }
        navtex_msg_t *m = slot(l);
        memcpy(m->id, l->tail + n - 4, 4);
        m->id[4] = '\0';
        m->len = 0;
        m->text[0] = '\0';
        m->complete = false;
        l->open = true;
        l->tail[0] = '\0';
        return;
    }
    if (!l->open) return;

    navtex_msg_t *m = slot(l);
    if (c == '\n' && !m->len) return;
    m->text[m->len++] = c;
    m->text[m->len] = '\0';
    if (n >= 4 && memcmp(l->tail + n - 4, "NNNN", 4) == 0 && m->len >= 4) {
        m->len -= 4;
        close_msg(l, true);
    } else if (m->len >= NAVTEX_MSG_MAX) {
        close_msg(l, false);
    }
}

void navtex_msg_abort(navtex_log_t *l)
{
    l->tail[0] = '\0';
    if (l->open) close_msg(l, false);
}

int navtex_msg_count(const navtex_log_t *l)
{
    uint32_t d = __atomic_load_n(&l->done, __ATOMIC_ACQUIRE);
    return d < NAVTEX_MSG_KEEP ? (int)d : NAVTEX_MSG_KEEP;
}

const navtex_msg_t *navtex_msg_get(const navtex_log_t *l, int i)
{
    if (i < 0 || i >= navtex_msg_count(l)) return 0;
    return &l->m[(l->done - 1 - (uint32_t)i) % (NAVTEX_MSG_KEEP + 1)];
}

const navtex_msg_t *navtex_msg_open(const navtex_log_t *l)
{
    return l->open ? &l->m[l->done % (NAVTEX_MSG_KEEP + 1)] : 0;
}

const char *navtex_msg_subject(char b2)
{
    switch (b2) {
    case 'A': case 'L': return "Navigational warning";
    case 'B': return "Weather warning";
    case 'C': return "Ice report";
    case 'D': return "Search and rescue";
    case 'E': return "Weather forecast";
    case 'F': return "Pilot service";
    case 'G': return "AIS";
    case 'H': return "LORAN";
    case 'J': return "Satellite navigation";
    case 'K': return "Navigation aid";
    case 'V': case 'W': case 'X': case 'Y': return "Special service";
    case 'Z': return "No messages";
    default:  return "Message";
    }
}
