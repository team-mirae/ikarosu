/*
 * Pure timing logic, compiled for the target and for the host tests (no register access here).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef TIMING_H
#define TIMING_H

#include <stdbool.h>
#include <stdint.h>

/* Highest SYSCLK the STM32L072 allows (range 1). Used when a clock's frequency can't be known from the
 * registers (HSE: no crystal frequency is known to us), which makes delays longer, never shorter. */
#define HCLK_UNKNOWN_HZ 32000000u

/* HCLK in Hz from the RCC registers as Bank 1 left them: SYSCLK source (MSI range, HSI16 with or without
 * its /4 divider, PLL from HSI16; HSE and PLL-from-HSE count as HCLK_UNKNOWN_HZ), then the AHB prescaler.
 * Nominal frequencies; callers add margin for oscillator error. */
uint32_t hclk_from_rcc(uint32_t rcc_cr, uint32_t rcc_cfgr, uint32_t rcc_icscr);

/* Clock cycles in `us` microseconds at `hz`, rounded up. Valid for us <= 100,000 and hz <= 40 MHz. */
uint32_t cycles_for_us(uint32_t hz, uint32_t us);

/* SW6 debounce (dip.md, "Requirement for the rewrite"): settle >= 1 ms after the pull-up is enabled, then
 * 10 consecutive low samples, each preceded by a wait >= 2 ms (>= 20 ms in all). The waits below carry a
 * 25 % (spacing) and 100 % (settle) margin over the requirement for oscillator tolerance. */
#define SW6_SETTLE_US   2000u
#define SW6_SPACING_US  2500u
#define SW6_SAMPLES     10u

typedef struct {
    bool (*pc4_is_low)(void *ctx);           /* true when PC4 reads 0 (switch ON) */
    void (*wait_us)(void *ctx, uint32_t us); /* waits at least us microseconds */
    void *ctx;
} sw6_io_t;

/* True only if all SW6_SAMPLES samples read low. Stops at the first high sample. */
bool sw6_debounce(const sw6_io_t *io);

#endif /* TIMING_H */
