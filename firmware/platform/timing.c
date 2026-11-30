/*
 * Pure timing logic: HCLK from RCC register values, microsecond-to-cycle conversion, SW6 debounce.
 *
 * SPDX-License-Identifier: MIT
 */
#include "timing.h"
#include "stm32l072_regs.h"

#define HSI16_HZ 16000000u
#define MSI_RANGE0_HZ 65536u

static uint32_t sysclk_from_rcc(uint32_t cr, uint32_t cfgr, uint32_t icscr)
{
    uint32_t hsi = (cr & RCC_CR_HSI16DIVF) ? HSI16_HZ / 4u : HSI16_HZ;

    switch (cfgr & RCC_CFGR_SWS) {
    case RCC_CFGR_SWS_MSI: {
        uint32_t range = (icscr & RCC_ICSCR_MSIRANGE) >> RCC_ICSCR_MSIRANGE_Pos;
        return MSI_RANGE0_HZ << range; /* 65.536 kHz .. 4.194 MHz; range 7 is reserved */
    }
    case RCC_CFGR_SWS_HSI16:
        return hsi;
    case RCC_CFGR_SWS_HSE:
        return HCLK_UNKNOWN_HZ;
    default: { /* PLL */
        static const uint8_t mul[16] = {3, 4, 6, 8, 12, 16, 24, 32, 48, 0, 0, 0, 0, 0, 0, 0};
        uint32_t m = mul[(cfgr & RCC_CFGR_PLLMUL) >> RCC_CFGR_PLLMUL_Pos];
        uint32_t d = ((cfgr & RCC_CFGR_PLLDIV) >> RCC_CFGR_PLLDIV_Pos) + 1u; /* 1: /2, 2: /3, 3: /4 */
        if ((cfgr & RCC_CFGR_PLLSRC) || m == 0u || d < 2u) {
            return HCLK_UNKNOWN_HZ; /* HSE source or a reserved setting */
        }
        return hsi * m / d;
    }
    }
}

uint32_t hclk_from_rcc(uint32_t cr, uint32_t cfgr, uint32_t icscr)
{
    static const uint16_t ahb_div[8] = {2, 4, 8, 16, 64, 128, 256, 512};
    uint32_t sys = sysclk_from_rcc(cr, cfgr, icscr);
    uint32_t hpre = (cfgr & RCC_CFGR_HPRE) >> RCC_CFGR_HPRE_Pos;
    if (hpre & 8u) {
        sys /= ahb_div[hpre & 7u];
    }
    return sys;
}

uint32_t cycles_for_us(uint32_t hz, uint32_t us)
{
    /* ceil(hz / 1000) * us fits in 32 bits for hz <= 40 MHz and us <= 100,000. */
    uint32_t per_ms = (hz + 999u) / 1000u;
    return (per_ms * us + 999u) / 1000u;
}

bool sw6_debounce(const sw6_io_t *io)
{
    io->wait_us(io->ctx, SW6_SETTLE_US);
    for (uint32_t i = 0; i < SW6_SAMPLES; i++) {
        io->wait_us(io->ctx, SW6_SPACING_US);
        if (!io->pc4_is_low(io->ctx)) {
            return false;
        }
    }
    return true;
}
