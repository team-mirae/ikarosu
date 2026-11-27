/* Host driver for ikarosu_tide: "<now ms> <request hex>" per stdin line -> "<handled> <reply hex>" per line. */
#include <stdio.h>
#include <string.h>

#include "../keyboard/modules/pfu/ikarosu_tide.h"

int main(void) {
    char line[512];
    while (fgets(line, sizeof line, stdin)) {
        unsigned long now = 0;
        uint8_t req[64] = {0}, rep[64];
        size_t n = 0;
        char *p = line;
        if (sscanf(p, "%lu", &now) != 1) continue;
        p = strchr(p, ' ');
        while (p && *p == ' ') p++;
        while (p && n < 64 && sscanf(p, "%2hhx", &req[n]) == 1) { n++; p += 2; }
        int k = ikarosu_tide_handle(req, rep, (uint32_t)now);
        printf("%d ", k);
        for (int j = 0; k && j < 64; j++) printf("%02x", rep[j]);
        printf("\n");
        fflush(stdout);
    }
    return 0;
}
