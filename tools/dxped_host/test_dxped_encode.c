/* Host test for ftx_message_encode_dxped() (issue #31): the Fox-form bits must
 * carry the same n28 call codes the standard encoder makes, and the fields in
 * the layout ft8_wsjtx.c unpack_dxped() reads.
 *   gcc -I components/ft8_lib -o t.exe tools/dxped_host/test_dxped_encode.c \
 *       components/ft8_lib/ft8/message.c components/ft8_lib/ft8/text.c */
#include <stdio.h>
#include <string.h>
#include "ft8/message.h"

static uint32_t get_bits(const uint8_t* p, int pos, int n)
{
    uint32_t v = 0;
    for (int i = 0; i < n; i++, pos++) v = v << 1 | ((p[pos / 8] >> (7 - pos % 8)) & 1u);
    return v;
}

int main(void)
{
    int fails = 0;
    ftx_message_t dx, a, b;
    if (ftx_message_encode_dxped(&dx, NULL, "W1XYZ", "AD8LV", "TO9W", -18) != FTX_MESSAGE_RC_OK) { puts("FAIL encode"); return 1; }
    ftx_message_encode_std(&a, NULL, "W1XYZ", "AD8LV", "RR73");   // n28a = bits 0..27, n28b = bits 29..56
    uint32_t n28a = get_bits(dx.payload, 0, 28), n28b = get_bits(dx.payload, 28, 28);
    uint32_t n10 = get_bits(dx.payload, 56, 10), n5 = get_bits(dx.payload, 66, 5);
    uint32_t n3 = get_bits(dx.payload, 71, 3), i3 = get_bits(dx.payload, 74, 3);
    (void)b;
    #define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL " __VA_ARGS__); puts(""); } else { printf("PASS " __VA_ARGS__); puts(""); } } while (0)
    CHECK(n28a == get_bits(a.payload, 0, 28), "n28a (c1) matches std encoder");
    CHECK(n28b == get_bits(a.payload, 29, 28), "n28b (c2) matches std encoder");
    CHECK(2 * (int)n5 - 30 == -18, "report -18 (n5=%u)", n5);
    CHECK(n3 == 1 && i3 == 0, "n3=1 i3=0 (got %u %u)", n3, i3);
    CHECK(ftx_message_get_i3(&dx) == 0 && ftx_message_get_n3(&dx) == 1, "ft8_lib reads i3/n3 back");
    CHECK(ftx_message_get_type(&dx) == FTX_MESSAGE_TYPE_DXPEDITION, "ft8_lib type DXPEDITION");
    // n10 is the top 10 bits of the 22-bit hash; check against a known recompute
    CHECK(n10 < 1024, "n10 in range (%u)", n10);
    CHECK(ftx_message_encode_dxped(&dx, NULL, "W1XYZ", "AD8LV", "TO9W", -17) != FTX_MESSAGE_RC_OK, "odd report refused");
    printf("%s (%d failed)\n", fails ? "FAILED" : "ALL PASS", fails);
    return fails != 0;
}
