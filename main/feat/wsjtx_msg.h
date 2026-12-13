#pragma once
/* F01: encoder for the WSJT-X UDP protocol (NetworkMessage.hpp, schema 2).
 * Pure C, no ESP-IDF, so test/wsjtx_udp_harness.c can check it on the host.
 * Each function writes one datagram to buf and returns its length, or 0 when
 * it does not fit. */
#include <stddef.h>
#include <stdint.h>

#define WSJTX_ID "QMX-Panadapter"

size_t wsjtx_msg_heartbeat(uint8_t *buf, size_t cap, const char *version);
size_t wsjtx_msg_status(uint8_t *buf, size_t cap, uint64_t dial_hz, const char *mode,
                        const char *de_call, const char *de_grid);
size_t wsjtx_msg_decode(uint8_t *buf, size_t cap, uint32_t ms_of_day, int snr_db,
                        double dt_s, uint32_t df_hz, const char *mode, const char *text);
size_t wsjtx_msg_logged_adif(uint8_t *buf, size_t cap, const char *record);
