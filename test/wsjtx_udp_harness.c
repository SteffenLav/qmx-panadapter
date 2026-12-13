/* Host check for feat/wsjtx_msg.c. Writes one of each datagram to stdout,
 * each as a 16-bit length and the bytes. Read by test/wsjtx_udp_check.py.
 *   gcc -Imain/feat test/wsjtx_udp_harness.c main/feat/wsjtx_msg.c -o wsjtx_h
 *   ./wsjtx_h | python test/wsjtx_udp_check.py */
#include <assert.h>
#include <stdio.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#include "wsjtx_msg.h"

static void emit(const uint8_t *b, size_t n)
{
    assert(n > 0);
    fputc((int)(n >> 8), stdout);
    fputc((int)(n & 0xff), stdout);
    fwrite(b, 1, n, stdout);
}

int main(void)
{
    uint8_t b[1024];
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    emit(b, wsjtx_msg_heartbeat(b, sizeof b, "2.3.0"));
    emit(b, wsjtx_msg_status(b, sizeof b, 7074000ULL, "FT8", "OZ1LAV", "JO65"));
    emit(b, wsjtx_msg_decode(b, sizeof b, 45015000, -12, 0.3, 1234, "~", "CQ OZ1LAV JO65"));
    emit(b, wsjtx_msg_logged_adif(b, sizeof b, "<CALL:5>K1ABC<MODE:3>FT8<EOR>\n"));
    assert(wsjtx_msg_decode(b, 20, 0, 0, 0, 0, "~", "x") == 0);   /* too small */
    return 0;
}
