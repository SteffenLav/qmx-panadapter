// F07: PSK31 transmit on the board: USB audio to the QMX in USB mode.
// Reached only through rtty_tx_send()/rtty_tx_stop(), so the RTTY page, its
// macros, the web page, the TX interlock and Stop are the same for both modes.
// Radio menu: SSB "Input" = USB, or nothing is emitted (the over is aborted).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

void psk31_tx_iface(uint8_t addr, uint8_t iface);   // from the UAC callback

// ⛔ KEYS THE RADIO when idle. end = stop once this text has gone.
esp_err_t psk31_tx_send(const char *text, bool end, char *err, size_t err_len);
void psk31_tx_stop(void);                            // safe when idle
bool psk31_tx_keyed(void);
bool psk31_tx_audio(uint8_t *addr, uint8_t *iface);  // the radio's audio out
void psk31_tx_status(int *queued, int *centre_hz, int *seconds);
