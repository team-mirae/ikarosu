/*
 * Data-EEPROM byte write (platform.md, "Ways back into Bank 1", 3.1). Runs from flash: programming the
 * data EEPROM only stalls flash fetches, it doesn't need RAM code.
 *
 * SPDX-License-Identifier: MIT
 */
#include "platform.h"
#include "cm0plus.h"
#include "stm32l072_regs.h"

#define FLASH_SR_ERRORS \
    (FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_SIZERR | FLASH_SR_OPTVERR | FLASH_SR_RDERR | \
     FLASH_SR_NOTZEROERR | FLASH_SR_FWWERR)

bool nvm_eeprom_write_byte(uint32_t addr, uint8_t value)
{
    if (addr < DATA_EEPROM_BASE || addr >= DATA_EEPROM_BASE + DATA_EEPROM_SIZE) {
        return false;
    }
    if (FLASH->PECR & FLASH_PECR_PELOCK) {
        FLASH->PEKEYR = FLASH_PEKEY1;
        FLASH->PEKEYR = FLASH_PEKEY2;
    }
    WAIT_UNTIL(!(FLASH->PECR & FLASH_PECR_PELOCK));
    WAIT_UNTIL(!(FLASH->SR & FLASH_SR_BSY));
    *PERIPH(volatile uint8_t, addr) = value;
    WAIT_UNTIL(!(FLASH->SR & FLASH_SR_BSY));
    bool ok = !(FLASH->SR & FLASH_SR_ERRORS);
    FLASH->PECR |= FLASH_PECR_PELOCK;
    return ok;
}
