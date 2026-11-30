/*
 * RAM-resident platform routines (platform.md, "RAM-resident code" and "Ways back into Bank 1").
 * Placed in .RamFunc (copied to SRAM with .data at reset) and compiled without LTO. They must not call
 * flash code: everything here is inline register access (checked by tools/check_ramcode.py).
 *
 * SPDX-License-Identifier: MIT
 */
#include "platform.h"
#include "cm0plus.h"
#include "stm32l072_regs.h"

#ifdef PLATFORM_HOST_MODEL
#define RAMFUNC __attribute__((noinline))
#else
#define RAMFUNC __attribute__((section(".RamFunc"), noinline, used))
#endif

volatile uint32_t platform_sw6_diag;

RAMFUNC void platform_reboot(void)
{
    cpu_irq_disable();
    cpu_system_reset();
}

#define SR_CLEAR_ALL \
    (FLASH_SR_EOP | FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_SIZERR | FLASH_SR_OPTVERR | FLASH_SR_RDERR | \
     FLASH_SR_FWWERR | FLASH_SR_NOTZEROERR)
#define SR_ERRORS (FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_SIZERR | FLASH_SR_NOTZEROERR | FLASH_SR_FWWERR)

RAMFUNC void platform_erase_bank2_vector_page(void)
{
    cpu_irq_disable();

    /* 1-2. Unlock PECR, then program memory. */
    if (FLASH->PECR & FLASH_PECR_PELOCK) {
        FLASH->PEKEYR = FLASH_PEKEY1;
        FLASH->PEKEYR = FLASH_PEKEY2;
        WAIT_UNTIL(!(FLASH->PECR & FLASH_PECR_PELOCK));
    }
    if (FLASH->PECR & FLASH_PECR_PRGLOCK) {
        FLASH->PRGKEYR = FLASH_PRGKEY1;
        FLASH->PRGKEYR = FLASH_PRGKEY2;
        WAIT_UNTIL(!(FLASH->PECR & FLASH_PECR_PRGLOCK));
    }

    /* 3. Idle, flags cleared (write 1s). */
    WAIT_UNTIL(!(FLASH->SR & FLASH_SR_BSY));
    FLASH->SR = SR_CLEAR_ALL;

    /* 4. Page erase: ERASE + PROG, then a word write of 0 anywhere in the page. */
    FLASH->PECR |= FLASH_PECR_ERASE | FLASH_PECR_PROG;
    *PERIPH(volatile uint32_t, FLASH_BANK2_BASE) = 0u;
    WAIT_UNTIL(!(FLASH->SR & FLASH_SR_BSY));

    /* 5. One read of the status: keep errors for the debugger, clear them and EOP. */
    uint32_t sr = FLASH->SR;
    if (sr & SR_ERRORS) {
        platform_sw6_diag = sr & SR_ERRORS;
        FLASH->SR = sr & SR_ERRORS;
    }
    if (sr & FLASH_SR_EOP) {
        FLASH->SR = FLASH_SR_EOP;
    }

    /* 6. Back to locked. */
    FLASH->PECR &= ~(FLASH_PECR_ERASE | FLASH_PECR_PROG);
    FLASH->PECR |= FLASH_PECR_PRGLOCK;
    FLASH->PECR |= FLASH_PECR_PELOCK;

    /* 7. Erased flash reads 0 on the L0. A mismatch only sets bit 31: the cleared boot flag is the fallback. */
    const volatile uint32_t *page = PERIPH(const volatile uint32_t, FLASH_BANK2_BASE);
    for (uint32_t i = 0; i < FLASH_PAGE_SIZE / 4u; i++) {
        if (page[i] != 0u) {
            platform_sw6_diag |= 1u << 31;
            break;
        }
    }

    /* 8. */
    cpu_system_reset();
}
