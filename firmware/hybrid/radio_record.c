/*
 * The radio record (usb.md 7.5 sub 0x05) and the request log (sub 0x06). See radio_record.h.
 *
 * Sealing without blocking the radio: the CRC (122 bytes, about 630 µs at 4 MHz) is computed with interrupts
 * enabled, so the SPI1 interrupt is never delayed by it. The dirty flag is cleared before the computation and every writer sets it
 * again; the CRC is stored (interrupts masked for a few instructions) only if nothing was written meanwhile,
 * otherwise the next pass tries again. A reset this firmware makes seals first, with interrupts masked.
 *
 * SPDX-License-Identifier: MIT
 */
#include "radio_record.h"

#include <string.h>

#include "cm0plus.h"

#if defined(HYBRID_HOST) || defined(PLATFORM_HOST_MODEL)
rrec_store_t rrec;
#else
__attribute__((section(".noinit"))) rrec_store_t rrec; /* not cleared by the startup code (platform.md) */
#endif

volatile uint8_t rrec_power;
volatile uint8_t rrec_output;
volatile bool rrec_dirty;

static uint32_t last_rx;   /* tick of the latest byte from the radio, this boot */
static bool rx_seen;       /* a byte arrived since this boot */
static uint32_t last_seal; /* tick of the latest seal */

#define SEAL_MIN_MS   250u /* 2026-12-02 (was 10): the 122-byte CRC every 10 ms cost up to ~6% CPU at 4 MHz */
#define SEAL_EVERY_MS 1000u

__attribute__((weak)) void rrec_hook_refresh(void) {}

uint16_t rrec_crc16(const uint8_t *p, uint32_t len)
{
    /* nibble table for poly 0x1021 */
    static const uint16_t t[16] = {0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7,
                                   0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF};
    uint16_t crc = 0xFFFFu;
    while (len--) {
        uint8_t b = *p++;
        crc = (uint16_t)((crc << 4) ^ t[(crc >> 12) ^ (b >> 4)]);
        crc = (uint16_t)((crc << 4) ^ t[(crc >> 12) ^ (b & 0x0Fu)]);
    }
    return crc;
}

static uint16_t store_crc(void) { return rrec_crc16((const uint8_t *)&rrec, RREC_CRC_LEN); }

static uint16_t ms_since_rx(uint32_t now)
{
    if (!rx_seen) {
        return rrec.d.ms_since_rx; /* no byte since this boot: the value at the reset */
    }
    uint32_t d = now - last_rx;
    return d > 0xFFFFu ? 0xFFFFu : (uint16_t)d;
}

/* ---- writers ------------------------------------------------------------------------------------------ */

static void ring_put(uint8_t code, uint32_t now)
{
    uint8_t h = (uint8_t)(rrec.head & (RREC_EVENTS - 1u));
    rrec.d.ring[h][0] = code;
    rrec.d.ring[h][1] = (uint8_t)now;
    rrec.d.ring[h][2] = (uint8_t)(now >> 8);
    rrec.head = (uint8_t)((h + 1u) & (RREC_EVENTS - 1u));
    rrec_mark();
}

void rrec_event(uint8_t code, uint32_t now)
{
    ring_put(code, now);
    rrec.d.power = rrec_power;
    rrec.d.output = rrec_output;
}

void rlog_put(uint8_t event, uint8_t arg, uint32_t now)
{
    rlog_t *g = &rrec.log;
    uint8_t slot;
    if (g->used < RLOG_ENTRIES) {
        slot = (uint8_t)(g->oldest + g->used);
        if (slot >= RLOG_ENTRIES) {
            slot = (uint8_t)(slot - RLOG_ENTRIES);
        }
        g->used++;
    } else {
        slot = g->oldest; /* full: the oldest entry is overwritten */
        g->oldest = (uint8_t)(g->oldest + 1u == RLOG_ENTRIES ? 0u : g->oldest + 1u);
    }
    g->e[slot][0] = event;
    g->e[slot][1] = arg;
    g->e[slot][2] = (uint8_t)(now >> 8);
    rrec_mark();
}

void rlog_refused(uint8_t arg, uint32_t now)
{
    if (rrec.log.refused != 0xFFFFu) {
        rrec.log.refused++;
    }
    rlog_put(RLOG_REFUSED, arg, now);
}

void rrec_rx_byte(uint32_t now)
{
    if (rrec.d.rx_bytes != 0xFFFFFFFFu) {
        rrec.d.rx_bytes++;
    }
    last_rx = now;
    rx_seen = true;
    rrec_mark();
}

/* ---- sealing ------------------------------------------------------------------------------------------- */

void rrec_seal(uint32_t now)
{
    rrec.d.ms_since_rx = ms_since_rx(now);
    rrec.crc = store_crc();
    rrec_dirty = false;
    last_seal = now;
}

void rrec_service(uint32_t now)
{
    uint32_t since = now - last_seal;
    if (!((rrec_dirty && since >= SEAL_MIN_MS) || since >= SEAL_EVERY_MS)) {
        return;
    }
    last_seal = now;
    rrec_dirty = false;
    rrec.d.ms_since_rx = ms_since_rx(now); /* only the sealer writes this byte pair */
    uint16_t crc = store_crc();
    uint32_t m = cpu_irq_save();
    if (!rrec_dirty) {
        rrec.crc = crc;
    }
    cpu_irq_restore(m);
}

void rrec_pre_reset(uint8_t why, uint32_t now)
{
    uint32_t m = cpu_irq_save();
    if (rrec.magic == RREC_MAGIC) {
        rrec.why = why;
        rrec_seal(now);
    }
    cpu_irq_restore(m);
}

/* ---- boot, clear, read ---------------------------------------------------------------------------------- */

uint8_t rrec_hw_cause(uint8_t flags, uint8_t prev)
{
    /* RCC_CSR bits 31..24 (RM0376): LPWR, WWDG, IWDG, SFT, POR/BOR, PIN, OBL, FW. The flags are sticky until
     * cleared with RMVF, which this firmware never does (Bank 1 sees them as it always has): a flag that is new
     * since the previous boot names the cause; with none new, the same cause happened again. PIN is set by every
     * internal reset too, so it comes last. */
    static const uint8_t order[8][2] = {{7, RREC_HW_LPWR}, {6, RREC_HW_WWDG}, {5, RREC_HW_IWDG}, {4, RREC_HW_SOFT},
                                        {3, RREC_HW_POR},  {1, RREC_HW_OBL},  {0, RREC_HW_FW},   {2, RREC_HW_PIN}};
    uint8_t f = (uint8_t)(flags & (uint8_t)~prev);
    if (!f) {
        f = flags;
    }
    for (unsigned i = 0; i < 8u; i++) {
        if (f & (1u << order[i][0])) {
            return order[i][1];
        }
    }
    return RREC_HW_NONE;
}

static void clear_data(void)
{
    memset(&rrec.d, 0, sizeof rrec.d);
    memset(&rrec.log, 0, sizeof rrec.log);
    rrec.magic = RREC_MAGIC;
    rrec.d.version = RREC_VERSION;
    rrec.d.profile = 0xFFu;
    rrec.d.ms_since_rx = 0xFFFFu;
    rrec.d.power = rrec_power;
    rrec.d.output = rrec_output;
    rrec.head = 0u;
    rrec.why = 0u;
    rrec.pad = 0u;
    rrec.pad2 = 0u;
}

void rrec_boot(uint32_t csr, uint32_t now)
{
    uint8_t flags = (uint8_t)(csr >> 24);
    bool valid = rrec.magic == RREC_MAGIC && rrec.d.version == RREC_VERSION && rrec.head < RREC_EVENTS &&
                 rrec.log.used <= RLOG_ENTRIES && rrec.log.oldest < RLOG_ENTRIES && rrec.crc == store_crc();
    rx_seen = false;
    if (valid) {
        uint8_t why = rrec.why & 0x0Fu;
        rrec.d.cause = (uint8_t)(rrec_hw_cause(flags, rrec.csr_prev) | (why << 4));
        if (rrec.d.resets != 0xFFu) {
            rrec.d.resets++;
        }
        ring_put(RREC_EV_RESET, now); /* the state bytes stay as at the reset */
    } else {
        clear_data(); /* counts nothing else */
        rrec.d.cause = rrec_hw_cause(flags, 0u);
    }
    rrec.why = 0u;
    rrec.csr_prev = flags;
    rrec_seal(now);
}

void rrec_clear(uint32_t now)
{
    uint32_t m = cpu_irq_save();
    uint8_t cause = rrec.d.cause, prev = rrec.csr_prev;
    clear_data();
    rrec.d.cause = cause;
    rrec.csr_prev = prev;
    rrec_mark();
    cpu_irq_restore(m);
    rrec_hook_refresh();
    m = cpu_irq_save();
    rrec_seal(now);
    cpu_irq_restore(m);
}

void rrec_read(uint8_t out[RREC_SIZE], uint32_t now)
{
    uint32_t m = cpu_irq_save();
    memcpy(out, &rrec.d, RREC_SIZE);
    uint8_t h = (uint8_t)(rrec.head & (RREC_EVENTS - 1u));
    for (unsigned i = 0; i < RREC_EVENTS; i++) {
        memcpy(out + 32u + 3u * i, rrec.d.ring[(h + i) & (RREC_EVENTS - 1u)], 3);
    }
    uint16_t ms = ms_since_rx(now);
    cpu_irq_restore(m);
    out[30] = (uint8_t)ms;
    out[31] = (uint8_t)(ms >> 8);
}

void rlog_read(uint8_t out[RLOG_SIZE])
{
    memset(out, 0, RLOG_SIZE);
    uint32_t m = cpu_irq_save();
    const rlog_t *g = &rrec.log;
    uint8_t used = g->used <= RLOG_ENTRIES ? g->used : RLOG_ENTRIES;
    uint8_t k = g->oldest < RLOG_ENTRIES ? g->oldest : 0u;
    out[0] = used;
    out[1] = k;
    out[2] = (uint8_t)g->refused;
    out[3] = (uint8_t)(g->refused >> 8);
    for (unsigned i = 0; i < used; i++) {
        memcpy(out + 4u + 3u * i, g->e[k], 3);
        k = (uint8_t)(k + 1u == RLOG_ENTRIES ? 0u : k + 1u);
    }
    cpu_irq_restore(m);
}

/* ---- 0xF0 sub 0x05 / 0x06 / 0x03 (usb/pfu_diag.h), USB task ------------------------------------------------- */

void hyb_diag_radio_record(uint8_t out[RREC_SIZE]) { rrec_read(out, rrec_now()); }

void hyb_diag_request_log(uint8_t out[RLOG_SIZE]) { rlog_read(out); }

void hyb_diag_radio_clear(void) { rrec_clear(rrec_now()); }
