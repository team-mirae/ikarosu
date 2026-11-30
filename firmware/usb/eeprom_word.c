/*
 * Data-EEPROM word writes (eeprom.md, RM0376 3.3.4: data EEPROM word programming with FIX = 0, the hardware
 * erases first only when needed). Runs from flash: programming the data EEPROM only stalls flash fetches.
 *
 * SPDX-License-Identifier: MIT
 */
#include "eeprom_word.h"

#include "cm0plus.h"
#include "platform.h"
#include "stm32l072_regs.h"

#define SR_WRITE_ERRORS \
    (FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_SIZERR | FLASH_SR_NOTZEROERR | FLASH_SR_FWWERR)

uint32_t eeprom_word_read(uint32_t addr) { return *PERIPH(volatile uint32_t, addr); }

static bool unlock(void)
{
    if (FLASH->PECR & FLASH_PECR_PELOCK) {
        FLASH->PEKEYR = FLASH_PEKEY1;
        FLASH->PEKEYR = FLASH_PEKEY2;
    }
    return !(FLASH->PECR & FLASH_PECR_PELOCK);
}

bool eeprom_word_write(uint32_t addr, uint32_t value)
{
    if (addr < DATA_EEPROM_BASE || addr + 4u > DATA_EEPROM_BASE + DATA_EEPROM_SIZE || (addr & 3u)) {
        return false;
    }
    if (eeprom_word_read(addr) == value) {
        return true;
    }
    if (!unlock()) {
        return false;
    }
    WAIT_UNTIL(!(FLASH->SR & FLASH_SR_BSY));
    FLASH->SR = SR_WRITE_ERRORS | FLASH_SR_EOP;
    *PERIPH(volatile uint32_t, addr) = value;
    WAIT_UNTIL(!(FLASH->SR & FLASH_SR_BSY));
    bool ok = !(FLASH->SR & SR_WRITE_ERRORS) && eeprom_word_read(addr) == value;
    FLASH->PECR |= FLASH_PECR_PELOCK;
    return ok;
}

/* As stock A2.49's E0 handler: unlock if locked, wait BSY, write, wait BSY, relock; no error check. */
static void e0_word(uint32_t addr, uint32_t value)
{
    if (FLASH->PECR & FLASH_PECR_PELOCK) {
        FLASH->PEKEYR = FLASH_PEKEY1;
        FLASH->PEKEYR = FLASH_PEKEY2;
    }
    WAIT_UNTIL(!(FLASH->SR & FLASH_SR_BSY));
    *PERIPH(volatile uint32_t, addr) = value;
    WAIT_UNTIL(!(FLASH->SR & FLASH_SR_BSY));
    FLASH->PECR |= FLASH_PECR_PELOCK;
}

void eeprom_e0_handoff(void)
{
    cpu_irq_disable();
    e0_word(EEPROM_E0_BOOT_FLAG, 0x00000000u);
    e0_word(EEPROM_E0_COMPANION, 0x00000000u);
    e0_word(EEPROM_E0_UPDATE_REQ, 0x00000001u);
    platform_reset(); /* Bank 1 starts in updater mode */
}
