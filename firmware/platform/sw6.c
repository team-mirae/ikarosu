/*
 * SW6 at boot (archived-docs/20261202/spec/dip.md "SW6: recovery", platform.md "Platform init" step 2).
 *
 * The debounce is timed with SysTick counting the processor clock, whose frequency is read from the RCC
 * registers Bank 1 left (timing.c: hclk_from_rcc). That satisfies dip.md's requirement of a delay timed
 * against a clock the code knows; unknown sources (HSE) count as the 32 MHz maximum, so delays only get longer.
 *
 * SPDX-License-Identifier: MIT
 */
#include "platform.h"
#include "cm0plus.h"
#include "gpio.h"
#include "stm32l072_regs.h"
#include "timing.h"

#define EEPROM_BANK2_BOOT_FLAG 0x08080360u  /* eeprom.md 0x0360; SW6 clears its byte */

static bool sw6_pc4_is_low(void *ctx)
{
    (void)ctx;
    return !gpio_read(DIP_SW6_PORT, DIP_SW6_PIN);
}

static void sw6_wait_us(void *ctx, uint32_t us)
{
    platform_delay_us_at(*(const uint32_t *)ctx, us);
}

void platform_sw6_check(void)
{
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN | RCC_IOPENR_GPIOCEN;
    (void)RCC->IOPENR;
    gpio_input_init(DIP_SW6_PORT, DIP_SW6_PIN, GPIO_PULL_UP);

    uint32_t hz = hclk_from_rcc(RCC->CR, RCC->CFGR, RCC->ICSCR);
    const sw6_io_t io = {sw6_pc4_is_low, sw6_wait_us, &hz};
    bool on = sw6_debounce(&io);
    if (!on) {
        return;
    }

    /* Back to PFU's updater: boot flag byte, then the vector page from RAM. Errors are not fatal: either
     * one alone keeps Bank 1 in its updater (platform.md, Edge cases). */
    (void)nvm_eeprom_write_byte(EEPROM_BANK2_BOOT_FLAG, 0x00u);
    platform_erase_bank2_vector_page();
}
