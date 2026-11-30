/*
 * Data-EEPROM word access for the USB task (eeprom.md "Writing the data EEPROM (all writers)") and the E0 path
 * to PFU's updater (eeprom.md "PFU words written on the way to Bank 1", usb.md 7.4).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef USB_EEPROM_WORD_H
#define USB_EEPROM_WORD_H

#include <stdbool.h>
#include <stdint.h>

/* EEPROM word at `addr` (absolute, 4-byte aligned). */
uint32_t eeprom_word_read(uint32_t addr);

/* The common writer: skip if equal; unlock PECR (PEKEY pair) if PELOCK; wait BSY; clear WRPERR, PGAERR, SIZERR,
 * NOTZEROERR, FWWERR and EOP; store; wait BSY; relock. True = none of the error flags set and the word reads
 * back equal (or it was already equal). Only addresses inside the data EEPROM are accepted. */
bool eeprom_word_write(uint32_t addr, uint32_t value);

/* E0 accepted and due (usb.md 7.4): interrupts masked; words 0x08080360 <- 0, 0x08080370 <- 0,
 * 0x08081350 <- 1 (each: unlock if locked, wait BSY, write, wait BSY, relock; no error check, as stock A2.49
 * does); system reset. Bank 2 is not erased. Never returns. */
__attribute__((noreturn)) void eeprom_e0_handoff(void);

#define EEPROM_E0_BOOT_FLAG   0x08080360u
#define EEPROM_E0_COMPANION   0x08080370u
#define EEPROM_E0_UPDATE_REQ  0x08081350u

#endif /* USB_EEPROM_WORD_H */
