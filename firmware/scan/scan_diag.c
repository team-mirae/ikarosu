/*
 * The scan's side of the diagnostic command 0xF0 (usb.md 7.5, revised 2026-12-01 after the hardware failure):
 * per-key values by kind, the scan timing bytes, the reset request. Reads only; the record itself is written by
 * the RAM pass code (scan_ram.c). Called from the USB task. Compiled for the host tests too.
 *
 * SPDX-License-Identifier: MIT
 */
#include "pfu_diag.h"
#include "scan.h"
#include "scan_internal.h"

#include "settings_record.h"

static void diag_clear(void)
{
    for (unsigned i = 0; i < SCAN_CELLS; i++) {
        scan_diag_min[i] = 0xFFFFu;
        scan_diag_max[i] = 0u;
        scan_diag_changes[i] = 0u;
        scan_diag_short[i] = 0u;
        scan_diag_quick[i] = 0u;
        scan_diag_up_max[i] = 0u;
        scan_diag_down_min[i] = 0xFFFFu;
    }
    scan_timing.warm_min = 0xFFFFu;
    scan_timing.warm_max = 0u;
    scan_timing.pass_max = 0u;
    scan_timing.adc_timeouts = 0u;
    scan_timing.invalid = 0u;
}
/* usb.md 7.5 sub 0x03: applied by scan_pass (flash) before the cells of the next pass, in the scan task. */
static uint8_t diag_reset_done;
void scan_diag_reset_apply(void)
{
    uint8_t req = scan_diag_reset_req;
    if (req != diag_reset_done) {
        diag_reset_done = req;
        diag_clear();
    }
}
void scan_diag_init(void)
{
    for (unsigned i = 0; i < SCAN_CELLS; i++) {
        scan_diag_latest[i] = 0u;
        scan_diag_edge_ms[i] = (uint16_t)(0u - SCAN_EDGE_OLD_MS); /* boot is tick 0: long ago */
    }
    scan_timing = (scan_timing_t){.off_last = 0xFFFFu};
    diag_clear();
}

static uint32_t s_aged_ms;
static bool s_aged;

void scan_diag_age_edges(uint32_t now_ms)
{
    uint32_t d = now_ms - s_aged_ms;
    if (s_aged && d < SCAN_EDGE_OLD_MS / 2u) {
        return; /* every 16 s while scanning */
    }
    /* After this, every age is at most SCAN_EDGE_OLD_MS; by the next call (less than SCAN_EDGE_OLD_MS later, or
     * all are reset) at most 65,535: the 16-bit difference never wraps. */
    bool all = !s_aged || d >= SCAN_EDGE_OLD_MS;
    s_aged = true;
    s_aged_ms = now_ms;
    uint16_t now = (uint16_t)now_ms;
    uint16_t old = (uint16_t)(now - SCAN_EDGE_OLD_MS);
    for (unsigned i = 0; i < SCAN_CELLS; i++) {
        if (all || (uint16_t)(now - scan_diag_edge_ms[i]) >= SCAN_EDGE_OLD_MS) {
            scan_diag_edge_ms[i] = old;
        }
    }
}

uint16_t scan_diag_value(unsigned kind, unsigned index)
{
    unsigned col = index / 8u, row = index % 8u;
    if (col >= SCAN_COLS || row >= SCAN_ROWS) {
        return 0u; /* outside the matrix: 0 for every kind */
    }
    unsigned i = SCAN_CELL(col, row);
    uint8_t st = scan_key_st[i]; /* the state first: the value it describes is final once it is stored */
    __asm volatile("" ::: "memory");
    uint16_t kv = scan_key_val[i];
    uint16_t t = (st & SCAN_KEY_TSET) ? kv : 0u;
    uint16_t f1 = *PERIPH(const volatile uint16_t, SCAN_FACTORY_F1_ADDR + 2u * SCAN_FACTORY_INDEX(col, row));
    switch (kind) {
    case 0:
        return scan_diag_latest[i];
    case 1:
        return scan_diag_min[i];
    case 2:
        return scan_diag_max[i];
    case 3:
        return t;
    case 4: /* T - F1[i] (the old tool's "rest") */
        return t ? (uint16_t)(t - f1) : 0u;
    case 5: /* learned rest once 16 valid samples were counted: T - F1 = rest when T is set (T = rest + F1) */
        if ((st & SCAN_KEY_NMASK) < SCAN_REST_SAMPLES) {
            return 0u;
        }
        return t ? (uint16_t)(t - f1) : (uint16_t)(kv >> 4);
    case 6:
        return st & SCAN_KEY_NMASK;
    case 7:
        return scan_diag_changes[i];
    case 8:
        return scan_diag_short[i];
    case 9:
        return scan_diag_quick[i];
    case 10:
        return scan_diag_up_max[i];
    case 11:
        return scan_diag_down_min[i];
    default:
        return 0u;
    }
}

void scan_diag_request_reset(void) { scan_diag_reset_req = (uint8_t)(scan_diag_reset_req + 1u); }

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

void scan_diag_timing(uint8_t out[PFU_DIAG_TIMING_LEN])
{
    const scan_timing_t *t = &scan_timing;
    put16(out + 0, t->warm_last);
    put16(out + 2, t->warm_min);
    put16(out + 4, t->warm_max);
    put16(out + 6, t->pass_last);
    put16(out + 8, t->pass_max);
    put16(out + 10, t->off_last);
    put16(out + 12, t->adc_timeouts);
    put16(out + 14, t->invalid);
    uint32_t n = t->passes;
    put16(out + 16, (uint16_t)n);
    put16(out + 18, (uint16_t)(n >> 16));
    out[20] = scan_on_battery ? 1u : 0u;
    out[21] = (uint8_t)scan_effective_rate(scan_on_battery, g_settings.scan_rate);
}
