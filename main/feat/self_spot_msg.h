// F03 self-spot: the POTA message. Pure C, host tested.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Mode name for a spot: the page's own digital mode wins over the radio's.
// page: "FT8"/"FT4"/"RTTY"/"PSK31"/"OLIVIA"/... or NULL. cat: "CW", "USB", "LSB", "DiGi".
const char *self_spot_mode(const char *page, const char *cat);

// JSON body for POST https://api.pota.app/spot. Frequency is sent in kHz.
// reference: the first one if several are listed. False if call, reference or
// frequency is missing, or the body does not fit.
bool self_spot_json(char *out, size_t sz, const char *call, const char *reference,
                    uint32_t hz, const char *mode, const char *comment);
