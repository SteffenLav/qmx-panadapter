// Host test for main/adif/subdiv.c.
//
//   gcc -O2 -I main/adif tools/subdiv/test_subdiv.c main/adif/subdiv.c -o subdiv_test
//   ./subdiv_test [records.tsv]
//
// Fixed checks first. With a TSV ("dxcc<TAB>call<TAB>STATE<TAB>grid" per line,
// e.g. pulled from a LoTW report, which is private and never committed) it
// measures each rule against the confirmed STATE: how often it answers, and
// how often the answer is right.
#include "subdiv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char *code_of(int i) { return i < 0 ? "-" : subdiv_code(i); }

static void fixed(void)
{
    CHECK(subdiv_count() <= SUBDIV_MAX);
    CHECK(subdiv_group_size(0) == 51);       // 49 + AK + HI = 50 states + DC
    CHECK(subdiv_group_size(1) == 13);
    CHECK(subdiv_group_size(2) == 8);
    CHECK(subdiv_group_size(3) == 47);
    CHECK(strcmp(code_of(subdiv_index(291, " ny")), "NY") == 0);
    CHECK(strcmp(code_of(subdiv_index(6, "AK")), "AK") == 0);
    CHECK(subdiv_index(291, "AK") == subdiv_index(6, "AK"));   // one US group
    CHECK(strcmp(code_of(subdiv_index(339, "1")), "01") == 0);
    CHECK(subdiv_index(54, "OB") == subdiv_index(15, "IR"));
    CHECK(subdiv_index(54, "KO") >= 0);       // LoTW files Komi under 54
    CHECK(subdiv_index(291, "XX") < 0);
    CHECK(subdiv_index(230, "") < 0);
    CHECK(subdiv_index(209, "NY") < 0);       // entity not tracked
    // Grids: DM80 is Texas only; FN31 straddles CT/NJ/NY -> no answer.
    CHECK(strcmp(code_of(subdiv_from_grid(291, "dm80ab")), "TX") == 0);
    CHECK(subdiv_from_grid(291, "FN31") < 0);
    CHECK(subdiv_from_grid(50, "DM80") < 0);  // right square, wrong entity
    CHECK(subdiv_from_grid(291, "ZZ99") < 0);
    CHECK(subdiv_from_grid(291, "FN3") < 0);
    // Calls.
    CHECK(strcmp(code_of(subdiv_from_call(1, "VE3ABC")), "ON") == 0);
    CHECK(strcmp(code_of(subdiv_from_call(1, "va7xyz/p")), "BC") == 0);
    CHECK(strcmp(code_of(subdiv_from_call(1, "VY2ZM")), "PE") == 0);
    CHECK(strcmp(code_of(subdiv_from_call(1, "VO1AA")), "NL") == 0);
    CHECK(strcmp(code_of(subdiv_from_call(1, "VE9AA")), "NB") == 0);
    CHECK(subdiv_from_call(1, "VE3ABC/7") < 0);
    CHECK(subdiv_from_call(1, "K1ABC/VE3") < 0);
    CHECK(subdiv_from_call(1, "VE0XYZ") < 0);
    CHECK(strcmp(code_of(subdiv_from_call(150, "VK2ABC")), "NSW") == 0);
    CHECK(strcmp(code_of(subdiv_from_call(150, "VK7XX")), "TAS") == 0);
    CHECK(subdiv_from_call(291, "W1AW") < 0);
    CHECK(strcmp(code_of(subdiv_from_call(318, "BG4ABC")), "SH") == 0);
    CHECK(strcmp(code_of(subdiv_from_call(318, "BY1PK")), "BJ") == 0);
    CHECK(strcmp(code_of(subdiv_from_call(318, "BH7YZ")), "HI") == 0);
    CHECK(subdiv_from_call(318, "BG0ZZZ") < 0);   // area 0 has no M-Z
    // Config list.
    char gl[64];
    subdiv_groups_format(0x03, gl, sizeof gl);
    CHECK(strcmp(gl, "US,CA") == 0);
    subdiv_groups_format(0, gl, sizeof gl);
    CHECK(gl[0] == '\0');
    subdiv_groups_format(0xFF, gl, sizeof gl);
    CHECK(subdiv_groups_parse(gl) == 0xFF);
    CHECK(subdiv_groups_parse(" us , ja,XX") == 0x09);
    CHECK(subdiv_groups_parse("none") == 0);
    CHECK(subdiv_groups_parse("") == 0);
}

typedef struct { int asked, answered, right; } score_t;

static void tally(score_t *s, int got, int want)
{
    s->asked++;
    if (got >= 0) { s->answered++; if (got == want) s->right++; }
}

static void report(const char *what, int g, const score_t *s)
{
    if (!s->asked) return;
    printf("  %-5s %-3s %5d records: answers %5.1f %%, right %6.2f %% of answers (%d wrong)\n",
           what, subdiv_group_name(g), s->asked, 100.0 * s->answered / s->asked,
           s->answered ? 100.0 * s->right / s->answered : 0.0, s->answered - s->right);
}

static void measure(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) { printf("cannot open %s\n", path); fails++; return; }
    score_t call[SUBDIV_GROUPS] = {0}, grid[SUBDIV_GROUPS] = {0};
    int bad_code[SUBDIV_GROUPS] = {0}, with_state[SUBDIV_GROUPS] = {0};
    char line[256];
    while (fgets(line, sizeof line, f)) {
        // Split on every tab: strtok would merge an empty STATE into the grid.
        char *col[4] = {0};
        int nc = 0;
        line[strcspn(line, "\r\n")] = '\0';
        for (char *p = line; nc < 4; ) {
            col[nc++] = p;
            char *t = strchr(p, '\t');
            if (!t) break;
            *t = '\0';
            p = t + 1;
        }
        char *dx = col[0], *cl = col[1], *st = col[2], *gr = col[3];
        if (!dx || !cl) continue;
        uint16_t d = (uint16_t)atoi(dx);
        int g = subdiv_group_of_dxcc(d);
        if (g < 0 || !st || !st[0]) continue;
        with_state[g]++;
        int want = subdiv_index(d, st);
        if (want < 0) { bad_code[g]++; printf("  unknown STATE %s %s for %s\n", dx, st, cl); continue; }
        tally(&call[g], subdiv_from_call(d, cl), want);
        if (gr && strlen(gr) >= 4) tally(&grid[g], subdiv_from_grid(d, gr), want);
    }
    fclose(f);
    for (int g = 0; g < SUBDIV_GROUPS; g++) {
        if (!with_state[g]) continue;
        printf("%s: %d records with STATE, %d codes not in the table\n",
               subdiv_group_name(g), with_state[g], bad_code[g]);
        report("call", g, &call[g]);
        report("grid", g, &grid[g]);
    }
}

int main(int argc, char **argv)
{
    fixed();
    if (argc > 1) measure(argv[1]);
    printf("%s (%d failed)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
