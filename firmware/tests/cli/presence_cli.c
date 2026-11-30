/* Ported from recovery/tests (ours). Host driver for the presence chord core (firmware/keys/presence.c):
 *   k <now> <pos> <pressed>  -> "ok"
 *   q <now> <kind> <tag>     -> "0" / "1"   (presence_request)
 *   l <now>                  -> LED state
 *   h <now>                  -> ms held */
#include <stdio.h>

#include "presence.h"

int main(void) {
    char line[128];
    while (fgets(line, sizeof line, stdin)) {
        char op = 0;
        unsigned long now = 0, a = 0, b = 0;
        if (sscanf(line, "%c %lu %lu %lu", &op, &now, &a, &b) < 2) continue;
        if (op == 'k') { presence_key((int)a, (int)b, (uint32_t)now); printf("ok"); }
        else if (op == 'q') printf("%d", presence_request((presence_kind_t)a, (uint32_t)b, (uint32_t)now));
        else if (op == 'l') printf("%d", presence_led_state((uint32_t)now));
        else if (op == 'h') printf("%lu", (unsigned long)presence_held_ms((uint32_t)now));
        printf("\n");
        fflush(stdout);
    }
    return 0;
}
