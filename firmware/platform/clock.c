/*
 * The USB-powered clock tree, exactly in archived-docs/20261202/spec/platform.md order ("Clock tree", steps 1-17):
 * HSI16 -> PLL x4 /2 = 32 MHz SYSCLK, VOS range 1, flash latency 1 + prefetch, HSI48 trimmed by CRS from
 * USB SOF. Waits poll their flag without a timeout (platform.md open question 6, settled).
 *
 * SPDX-License-Identifier: MIT
 */
#include "platform.h"
#include "cm0plus.h"
#include "stm32l072_regs.h"

volatile uint32_t platform_core_clock_hz = PLATFORM_CORE_CLOCK_RESET_HZ;

/* CRS for HSI48 locked to USB SOF: 48,000 HSI48 cycles per 1 ms SOF. */
#define CRS_TRIM_DEFAULT  32u
#define CRS_RELOAD_SOF    47999u
#define CRS_FELIM_SOF     34u

void platform_clock_init_usb_tree(void)
{
    /* 1. HSI16 on. */
    RCC->CR |= RCC_CR_HSI16ON;
    WAIT_UNTIL(RCC->CR & RCC_CR_HSI16RDYF);

    /* 2. SYSCLK from HSI16 (Bank 1 may have left the PLL as system clock). */
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_HSI16;
    WAIT_UNTIL((RCC->CFGR & RCC_CFGR_SWS) == RCC_CFGR_SWS_HSI16);

    /* 3. PLL off. */
    RCC->CR &= ~RCC_CR_PLLON;
    WAIT_UNTIL(!(RCC->CR & RCC_CR_PLLRDY));

    /* 4. HSI16 undivided (the battery tree and Bank 1 may leave it /4). */
    RCC->CR &= ~RCC_CR_HSI16DIVEN;
    WAIT_UNTIL(!(RCC->CR & RCC_CR_HSI16DIVF));

    /* 5. AHB, APB1, APB2 undivided. */
    RCC->CFGR &= ~(RCC_CFGR_HPRE | RCC_CFGR_PPRE1 | RCC_CFGR_PPRE2);

    /* 6. HSI48 reference buffer: set explicitly, the wake path can arrive with it cleared. */
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    (void)RCC->APB2ENR;
    SYSCFG->CFGR3 |= SYSCFG_CFGR3_ENREF_HSI48;

    /* 7. HSI48 on. */
    RCC->CRRCR |= RCC_CRRCR_HSI48ON;
    WAIT_UNTIL(RCC->CRRCR & RCC_CRRCR_HSI48RDY);

    /* 8. USB (and RNG) clocked from the HSI48 RC oscillator. */
    RCC->CCIPR |= RCC_CCIPR_HSI48SEL;

    /* 9. CRS and USB clocks. */
    RCC->APB1ENR |= RCC_APB1ENR_CRSEN | RCC_APB1ENR_USBEN;
    (void)RCC->APB1ENR;

    /* 10. CRS: trim 32, reload 47,999, FELIM 34, SYNCSRC USB SOF, SYNCDIV /1, rising; then auto-trim and
     *     counter on. No CRS interrupt. */
    CRS->CR = CRS_TRIM_DEFAULT << CRS_CR_TRIM_Pos;
    CRS->CFGR = (CRS_RELOAD_SOF << CRS_CFGR_RELOAD_Pos) | (CRS_FELIM_SOF << CRS_CFGR_FELIM_Pos) |
                CRS_CFGR_SYNCSRC_USB;
    CRS->CR |= CRS_CR_AUTOTRIMEN | CRS_CR_CEN;

    /* 11. USB interrupt priority 2 (register value 0x80). Not enabled here. */
    nvic_set_priority(IRQ_USB, IRQ_PRIO_USB);

    /* 12. Voltage range 1 (1.8 V), other PWR_CR bits kept. */
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    (void)RCC->APB1ENR;
    PWR->CR = (PWR->CR & ~PWR_CR_VOS) | PWR_CR_VOS_RANGE1;
    WAIT_UNTIL(!(PWR->CSR & PWR_CSR_VOSF));

    /* 13. One wait state and prefetch, set together, other bits untouched. */
    FLASH->ACR |= FLASH_ACR_LATENCY | FLASH_ACR_PRFTEN;
    WAIT_UNTIL(FLASH->ACR & FLASH_ACR_LATENCY);

    /* 14. PLL: HSI16 x4 /2 = 32 MHz (VCO 64 MHz). */
    RCC->CFGR = (RCC->CFGR & ~(RCC_CFGR_PLLSRC | RCC_CFGR_PLLMUL | RCC_CFGR_PLLDIV)) | RCC_CFGR_PLLSRC_HSI16 |
                RCC_CFGR_PLLMUL_X4 | RCC_CFGR_PLLDIV_2;

    /* 15. PLL on. */
    RCC->CR |= RCC_CR_PLLON;
    WAIT_UNTIL(RCC->CR & RCC_CR_PLLRDY);

    /* 16. SYSCLK from the PLL. */
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_PLL;
    WAIT_UNTIL((RCC->CFGR & RCC_CFGR_SWS) == RCC_CFGR_SWS_PLL);

    /* 17. */
    platform_core_clock_hz = PLATFORM_CORE_CLOCK_USB_HZ;
}
