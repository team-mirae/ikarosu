/* Ported from recovery/tests (ours). Host driver for pfu_proto: one hex request per stdin line -> "<action> <reply hex>..." per line. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pfu_proto.h"

/* E0's presence check: allowed unless PROTO_E0_DENY is set (the chord itself is tested with presence_cli). */
int pfu_e0_allowed(void) { return getenv("PROTO_E0_DENY") == NULL; }

int main(void) {
    /* Default: the unit in the openhhkb passthrough capture. IKAROSU_TYPE/REV/SERIAL override it. */
    const char *t = getenv("IKAROSU_TYPE"), *r = getenv("IKAROSU_REV"), *s = getenv("IKAROSU_SERIAL");
    const pfu_identity_t id = {
        .type_number = t ? t : "PD-KB820BS", .revision = r ? r : "A7", .serial = s ? s : "",
        .version = "1.0.0-abc1234", .app_version = {0x0A, 0x02, 0x00, 0x00}, .boot_version = {0x0B, 0x02, 0x02, 0x06},
        .keyboard_mode = 0x01, .sleep_setting = 0x3C,
    };
    char line[512];
    while (fgets(line, sizeof line, stdin)) {
        unsigned dip = 0;
        uint8_t req[64] = {0}, rep[PFU_MAX_REPLIES * PFU_REPORT_LEN];
        size_t n = 0;
        char *p = line;
        if (sscanf(p, "%x", &dip) != 1) continue;
        p = strchr(p, ' ');
        while (p && *p == ' ') p++;
        while (p && n < 64 && sscanf(p, "%2hhx", &req[n]) == 1) { n++; p += 2; }
        pfu_action_t act;
        int k = pfu_handle_report(&id, (uint8_t)dip, req, 64, rep, &act);
        printf("%d", (int)act);
        for (int i = 0; i < k; i++) {
            printf(" ");
            for (int j = 0; j < PFU_REPORT_LEN; j++) printf("%02x", rep[i * PFU_REPORT_LEN + j]);
        }
        printf("\n");
        fflush(stdout);
    }
    return 0;
}
