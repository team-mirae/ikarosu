/* Host driver for pfu_proto: one hex request per stdin line -> "<action> <reply hex>..." per line. */
#include <stdio.h>
#include <string.h>

#include "../keyboard/keymap_generated.h"
#include "../keyboard/modules/pfu/pfu_proto.h"

int main(void) {
    const pfu_identity_t id = {
        .type_number = "PD-KB820BS", .revision = "A7", .serial = "",
        .app_version = {0x0A, 0x02, 0x00, 0x00}, .boot_version = {0x0B, 0x02, 0x02, 0x06},
        .keyboard_mode = 0x01, .sleep_setting = 0x3C,
        .standard = ikarosu_pfu_standard, .fn = ikarosu_pfu_fn,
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
