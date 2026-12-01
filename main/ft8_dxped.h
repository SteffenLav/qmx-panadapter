#pragma once
/* Fox/Hound (DXpedition mode) compound message: "c1 RR73; c2 <c3> rpt".
 *
 * One transmission from the Fox (c3, always sent as a 10-bit hash) carries TWO
 * messages: RR73 to hound c1 and a report to hound c2. Every consumer after the
 * decoder reads a message as "<to> <de> <rest>", so this form read token 2
 * ("RR73;") as the sender: a phantom station, a report to us that the QSO scan
 * never recognised, and the Fox's most distinctive message invisible to the
 * fox detector (issue #31, Dan AD8LV, 2026-12-01). A WSJT-X Fox sends this form
 * whenever two or more hounds are in its queue, so hound mode could not
 * complete against a real DXpedition pileup.
 *
 * Pure C, no ESP-IDF dependency, so it is host-testable (tools/dxped_host). */
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Split "c1 RR73; c2 c3 rpt". Returns false for any other shape. c3 keeps its
 * angle brackets as decoded ("<K6VHF/HR9>" or "<...>"). Any out pointer may be
 * NULL. */
bool ft8_dxped_split(const char *msg,
                     char *c1, size_t c1_sz, char *c2, size_t c2_sz,
                     char *c3, size_t c3_sz, char *rpt, size_t rpt_sz);

/* Rewrite a compound message as the ONE ordinary message that matters to us:
 *   - c1 is my_call  -> "c1 c3 RR73"
 *   - otherwise      -> "c2 c3 rpt"   (also when my_call is empty)
 * Both halves are FROM c3, so either keeps the row attributed to the Fox, and
 * the half addressed to us is the one the QSO machine must see. Returns false
 * (out untouched) if msg is not the compound form. */
bool ft8_dxped_normalise(const char *msg, const char *my_call,
                         char *out, size_t out_sz);

#ifdef __cplusplus
}
#endif
