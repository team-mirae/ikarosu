/* Host driver for ikarosu_tide. One command per stdin line, one answer per line:
 *   r <now> <request hex>          -> "<handled> <reply hex>"
 *   k <now> <usage> <edge> <mods>  -> "ok"       (a key the keyboard sent; numbers in hex)
 *   e <now>                        -> "<got> <event report hex>"
 *   o <now>                        -> "ok"       (another vendor command arrived)
 *   t <now> <usage>                -> "0" / "1"  (is this usage taken: left out of the USB reports?)
 *   f <now> <on>                   -> "ok"       (refuse tide while on: ANSI compatibility mode) */
#include <stdio.h>
#include <string.h>

#include "../keyboard/modules/pfu/ikarosu_tide.h"

int main(void) {
    char line[512];
    while (fgets(line, sizeof line, stdin)) {
        char op = 0;
        unsigned long now = 0;
        if (sscanf(line, "%c %lu", &op, &now) != 2) continue;
        uint8_t rep[64];
        if (op == 'r') {
            uint8_t req[64] = {0};
            size_t n = 0;
            char *p = strchr(line + 2, ' ');
            while (p && *p == ' ') p++;
            while (p && n < 64 && sscanf(p, "%2hhx", &req[n]) == 1) { n++; p += 2; }
            int k = ikarosu_tide_handle(req, rep, (uint32_t)now);
            printf("%d ", k);
            for (int j = 0; k && j < 64; j++) printf("%02x", rep[j]);
        } else if (op == 'k') {
            unsigned u = 0, e = 0, m = 0;
            sscanf(line, "%*c %*lu %x %x %x", &u, &e, &m);
            ikarosu_tide_key((uint16_t)u, (int)e, (uint8_t)m, (uint32_t)now);
            printf("ok");
        } else if (op == 'e') {
            int k = ikarosu_tide_next_event(rep, (uint32_t)now);
            printf("%d ", k);
            for (int j = 0; k && j < 64; j++) printf("%02x", rep[j]);
        } else if (op == 't') {
            unsigned u = 0;
            sscanf(line, "%*c %*lu %x", &u);
            printf("%d", ikarosu_tide_taken((uint16_t)u, (uint32_t)now));
        } else if (op == 'f') {
            unsigned on = 0;
            sscanf(line, "%*c %*lu %u", &on);
            ikarosu_tide_refuse((int)on);
            printf("ok");
        } else if (op == 'o') {
            ikarosu_tide_other_command((uint32_t)now);
            printf("ok");
        }
        printf("\n");
        fflush(stdout);
    }
    return 0;
}
