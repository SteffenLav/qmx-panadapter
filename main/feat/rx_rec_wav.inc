/* Shared with test/rx_rec_wav_harness.c so the test runs the real code. */
static void le16(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; }
static void le32(uint8_t *p, uint32_t v) { le16(p, v); le16(p + 2, v >> 16); }

void rx_rec_wav_header(uint8_t h[44], uint32_t rate, uint32_t len)
{
    memcpy(h, "RIFF", 4);  le32(h + 4, 36 + len);
    memcpy(h + 8, "WAVEfmt ", 8);  le32(h + 16, 16);
    le16(h + 20, 1);  le16(h + 22, 1);            // PCM, mono
    le32(h + 24, rate);  le32(h + 28, rate * 2);
    le16(h + 32, 2);  le16(h + 34, 16);
    memcpy(h + 36, "data", 4);  le32(h + 40, len);
}

