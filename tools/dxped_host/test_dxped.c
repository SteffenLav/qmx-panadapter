/* Host test for main/ft8_dxped.c (issue #31).
 *   gcc -I main -o build_dxped.exe tools/dxped_host/test_dxped.c main/ft8_dxped.c */
#include <stdio.h>
#include <string.h>
#include "ft8_dxped.h"

static int fails;
static void norm(const char *in, const char *me, const char *want)
{
    char out[64] = "(untouched)";
    bool ok = ft8_dxped_normalise(in, me, out, sizeof out);
    const char *got = ok ? out : "(not compound)";
    int pass = strcmp(got, want) == 0;
    if (!pass) fails++;
    printf("%s  '%s' me=%s -> '%s'%s%s\n", pass ? "PASS" : "FAIL", in, me, got,
           pass ? "" : "  want ", pass ? "" : want);
}

int main(void)
{
    // Dan's case: report to me in the c2 slot, Fox hash unresolved
    norm("W1XYZ RR73; AD8LV <...> -17", "AD8LV", "AD8LV <...> -17");
    // RR73 to me in the c1 slot, Fox resolved
    norm("AD8LV RR73; W1XYZ <K6VHF/HR9> -12", "AD8LV", "AD8LV <K6VHF/HR9> RR73");
    // Not addressed to me: the report half
    norm("K1AA RR73; K2BB <TO9W> +03", "AD8LV", "K2BB <TO9W> +03");
    norm("K1AA RR73; K2BB <TO9W> +03", "", "K2BB <TO9W> +03");
    // Ordinary messages are left alone
    norm("AD8LV K6VHF/HR9 -17", "AD8LV", "(not compound)");
    norm("CQ TO9W FK88", "AD8LV", "(not compound)");
    norm("K1AA TO9W RR73", "AD8LV", "(not compound)");
    norm("K1AA RR73; K2BB <TO9W>", "AD8LV", "(not compound)");
    norm("K1AA RR73; K2BB <TO9W> R-03", "AD8LV", "(not compound)");
    norm("K1AA RR73; K2BB <TO9W> -03 X", "AD8LV", "(not compound)");
    norm("", "AD8LV", "(not compound)");
    printf("%s (%d failed)\n", fails ? "FAILED" : "ALL PASS", fails);
    return fails != 0;
}
