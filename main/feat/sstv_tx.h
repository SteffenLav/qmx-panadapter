// F11: SSTV transmit on the board: one card as USB audio to the QMX in USB
// mode. 14 MHz and up only (LSB transmit is not tried). Only the SSTV panel
// calls this; rtty_tx_stop() stops it.
// Radio menu: SSB "Input" = USB, or nothing is emitted (the over is aborted).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

// The picture as it will go on the air: SSTV_W x sstv_modes[mode].lines, RGB888.
// name is "card" or a name from sstv_rx_list_tx().
bool sstv_tx_compose(const char *name, int mode, uint8_t *rgb);
// ⛔ KEYS THE RADIO. mode is an sstv_mode_id_t.
esp_err_t sstv_tx_send(const char *name, int mode, char *err, size_t err_len);
void sstv_tx_stop(void);                    // safe when idle
bool sstv_tx_keyed(void);
int  sstv_tx_seconds(void);
const char *sstv_tx_error(void);            // of the last over, or ""
