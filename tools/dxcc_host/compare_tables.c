/* Host check for issue #36: where dxcc.c and geo_coords.c name a call
 * differently. Reads one call per line on stdin, prints call|dxcc|geo.
 *   gcc -I main/util -o build_cmp.exe tools/dxcc_host/compare_tables.c \
 *       main/util/dxcc.c main/util/geo_coords.c */
#include <stdio.h>
#include <string.h>
#include "dxcc.h"
#include "geo_coords.h"

int main(void)
{
    char line[64];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!line[0]) continue;
        const char *d = dxcc_lookup(line);
        const char *g = geo_coords_name_for_call(line);
        printf("%s|%s|%s\n", line, d ? d : "-", g ? g : "-");
    }
    return 0;
}
