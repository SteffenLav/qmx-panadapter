/* F17b: four SSB voice messages, stored as WAV on the microSD card.
 *
 * The recordings are made on a phone or PC and uploaded from the web page. The
 * Tab5's own microphones are not used: in USB mode the speaker holds the I2S
 * port with a TX-only channel, and a capture channel would take DMA RAM that
 * the USB host needs. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define VOICE_SLOTS  4
#define VOICE_MAX_S  30
#define VOICE_DIR    "/sdcard/qmx-panadapter/voice"
#define VOICE_MAX_BYTES (44 + VOICE_MAX_S * 48000 * 2 + 1024)

const char *voice_tx_name(int slot);      // "CQ", "Report", "QRZ", "73"
int  voice_tx_seconds(int slot);          // length, 0 = empty slot
bool voice_tx_store(int slot, const uint8_t *wav, size_t len);   // 16-bit PCM only
void voice_tx_path(int slot, char *out, size_t len);

/* ⛔ KEYS THE RADIO. USB or LSB only; band-guarded here and at key-down. */
esp_err_t voice_tx_send(int slot, char *err, size_t err_len);
void voice_tx_stop(void);                 // never refused
int  voice_tx_sending(void);              // slot on air, or -1
const char *voice_tx_error(void);         // why the last over failed, "" = it did not

/* Tab5 speaker, not the radio. false: the speaker is off or in use. */
bool voice_tx_listen(int slot);
