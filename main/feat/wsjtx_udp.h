#pragma once
/* F01: send decodes and logged QSOs as WSJT-X UDP datagrams to one host
 * (GridTracker, JTAlert, N1MM and others). Off until a host is set:
 *   {"action":"wsjtx_udp","host":"192.168.1.20","port":2237}
 * The host is an IPv4 address; "" turns it off. Nothing is received. */
#include <stdbool.h>
#include <stdint.h>
#include "adif_log.h"

void wsjtx_udp_init(void);                      /* from app init (internal stack) */
void wsjtx_udp_get(char *host, size_t host_sz, int *port);
bool wsjtx_udp_set(const char *host, int port); /* false = not an IPv4 address */

/* Both only queue: cheap, never block, safe from the decode task. */
void wsjtx_udp_decode(const char *text, int snr_db, int df_hz,
                      int64_t utc_sec, int dt_ms);
void wsjtx_udp_qso(const adif_qso_t *q);
