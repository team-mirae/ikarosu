/*
 * Diagnostic command 0xF0 (usb.md 7.5). Request `AA AA F0 <sub> <len> <payload>`, reply
 * `55 55 F0 <status> <sub> <n> <data>`, the rest 0. Read-only: nothing here writes flash or EEPROM or changes a key
 * decision; sub 0x03 only asks the scan task to clear its diagnostic counters and clears the radio record (RAM).
 *
 * SPDX-License-Identifier: MIT
 */
#include "pfu_diag.h"

#include <stdbool.h>
#include <string.h>

#include "platform.h"
#include "stm32l072_regs.h"

#define EE_BASE 0x08080000u

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

void pfu_diag_reply(const uint8_t *req, uint16_t len, uint8_t out[64])
{
    uint8_t sub = len > 3u ? req[3] : 0u;
    uint8_t plen = len > 4u ? req[4] : 0xFFu;
    const uint8_t *p = req + 5;
    uint8_t *data = out + 6;
    unsigned n = 0;
    bool ok = false;

    memset(out, 0, 64);
    out[0] = 0x55;
    out[1] = 0x55;
    out[2] = PFU_DIAG_CMD;
    out[4] = sub;

    if (len < 5u || (unsigned)5u + plen > len) {
        ok = false; /* the payload isn't all there */
    } else if (sub == 0x01u && plen == 3u) {
        unsigned off = (unsigned)p[0] | ((unsigned)p[1] << 8), cnt = p[2];
        /* only the factory tables (T0, F1, T2 and their words up to 0x0808133F): never tide keys or records */
        if (cnt <= PFU_DIAG_EE_MAX && off >= PFU_DIAG_EE_FIRST && off + cnt <= PFU_DIAG_EE_END) {
            for (unsigned i = 0; i < cnt; i++) {
                data[i] = *PERIPH(const volatile uint8_t, EE_BASE + off + i);
            }
            n = cnt;
            ok = true;
        }
    } else if (sub == 0x02u && plen == 3u) {
        unsigned kind = p[0], start = p[1], cnt = p[2];
        if (kind <= PFU_DIAG_KIND_MAX && cnt <= 29u && start + cnt <= 128u) {
            for (unsigned i = 0; i < cnt; i++) {
                put16(data + 2u * i, scan_diag_value(kind, start + i));
            }
            n = 2u * cnt;
            ok = true;
        }
    } else if (sub == 0x03u && plen == 0u) {
        scan_diag_request_reset();
        hyb_diag_radio_clear();
        ok = true;
    } else if (sub == 0x04u && plen == 0u) {
        scan_diag_timing(data);
        n = PFU_DIAG_TIMING_LEN;
        ok = true;
    } else if (sub == 0x05u && plen == 0u) {
        hyb_diag_radio_record(data);
        n = PFU_DIAG_RADIO_LEN;
        ok = true;
    } else if (sub == 0x06u && plen == 0u) {
        hyb_diag_request_log(data);
        n = PFU_DIAG_REQLOG_LEN;
        ok = true;
    } else if (sub == 0x07u && plen == 0u) {
        rtos_stack_marks(data);
        n = PFU_DIAG_STACKS_LEN;
        ok = true;
    }
    out[3] = ok ? 0u : 1u;
    out[5] = (uint8_t)n;
}
