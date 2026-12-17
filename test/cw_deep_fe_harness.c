/* Compare cwd_spectrogram() with the reference. Usage: harness in.f32 ref.f32
 * in.f32 = audio at 3200 Hz, ref.f32 = decode_morse.audio_to_spectrogram output.
 * gcc -O2 -I main/feat -o fe test/cw_deep_fe_harness.c main/feat/cw_deep_fe.c -lm */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "cw_deep_fe.h"
static float *rd(const char *p, size_t *n)
{
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
    fseek(f, 0, SEEK_END); *n = ftell(f) / 4; fseek(f, 0, SEEK_SET);
    float *a = malloc(*n * 4); if (fread(a, 4, *n, f) != *n) exit(2); fclose(f); return a;
}
int main(int argc, char **argv)
{
    size_t n, nr; float *a = rd(argv[1], &n), *r = rd(argv[2], &nr);
    float *o = malloc(cwd_frames(n) * CWD_BINS * 4);
    size_t fr = cwd_spectrogram(a, n, o);
    printf("frames %zu (ref %zu)\n", fr, nr / CWD_BINS);
    if (fr * CWD_BINS != nr) { puts("FAIL: size"); return 1; }
    double mx = 0; for (size_t i = 0; i < nr; i++) { double d = fabs(o[i] - r[i]); if (d > mx) mx = d; }
    printf("max abs difference %.2e\n", mx);
    puts(mx < 1e-3 ? "PASS" : "FAIL"); return mx >= 1e-3;
}
