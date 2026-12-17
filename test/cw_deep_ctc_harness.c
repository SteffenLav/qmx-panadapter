/* Feed the C stitcher the model logits per window and print the transcript.
 * Input file: text lines "start_frame end_sample final n" followed by n*42 floats in a
 * binary file. Usage: harness windows.txt logits.f32  -> prints the transcript.
 * gcc -O2 -I main/feat -o ctc test/cw_deep_ctc_harness.c main/feat/cw_deep_ctc.c -lm */
#include <stdio.h>
#include <stdlib.h>
#include "cw_deep_ctc.h"
int main(int argc, char **argv)
{
    FILE *w = fopen(argv[1], "r"), *l = fopen(argv[2], "rb");
    if (!w || !l) return 2;
    static float sums[CWDS_ROWS * CWDS_CLASSES], wt[CWDS_ROWS];
    cwds_t s; cwds_init(&s, sums, wt);
    long sf, es; int fin, n; char out[256];
    while (fscanf(w, "%ld %ld %d %d", &sf, &es, &fin, &n) == 4) {
        float *lg = malloc(sizeof(float) * n * CWDS_CLASSES);
        if (fread(lg, 4, (size_t)n * CWDS_CLASSES, l) != (size_t)n * CWDS_CLASSES) return 2;
        long want = cwds_window_start(&s, es);
        if (fin == 0 && es > 0 && want != sf) { fprintf(stderr, "window start mismatch %ld vs %ld\n", want, sf); return 3; }
        cwds_add_window(&s, sf, lg, n, fin);
        cwds_take(&s, fin, out, sizeof out); fputs(out, stdout);
        free(lg);
    }
    putchar('\n'); return 0;
}
