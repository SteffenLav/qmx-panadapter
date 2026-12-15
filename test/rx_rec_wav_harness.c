/* F17: the WAV header the recorder writes. Checks field values and byte order. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#define RX_REC_RATE_HZ 12000
/* include the function under test without the firmware headers */
#include "../main/feat/rx_rec_wav.inc"
int main(void)
{
    uint8_t h[44];
    rx_rec_wav_header(h, 12000, 24000);
    int bad = 0;
#define CHK(c) do { if (!(c)) { printf("FAIL line %d\n", __LINE__); bad++; } } while (0)
    CHK(!memcmp(h, "RIFF", 4)); CHK(!memcmp(h + 8, "WAVEfmt ", 8)); CHK(!memcmp(h + 36, "data", 4));
    CHK(h[4] == ((36 + 24000) & 255) && h[5] == ((36 + 24000) >> 8));
    CHK(h[16] == 16 && h[20] == 1 && h[22] == 1);
    CHK(h[24] == (12000 & 255) && h[25] == (12000 >> 8));       /* 12000 = 0x2EE0 */
    CHK(h[28] == (24000 & 255) && h[29] == (24000 >> 8));       /* byte rate */
    CHK(h[32] == 2 && h[34] == 16);
    CHK(h[40] == (24000 & 255) && h[41] == (24000 >> 8) && h[42] == 0);
    printf(bad ? "rx_rec_wav_harness: FAILED\n" : "rx_rec_wav_harness: OK\n");
    return bad != 0;
}
