/*
 * Keymap slots in the data EEPROM (main build; eeprom.md "Keymap slots", vial.md 7): load at key-task start,
 * save in the background from the USB task, one word per pass.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef KEYS_KEYMAP_STORE_H
#define KEYS_KEYMAP_STORE_H

#include <stdbool.h>
#include <stdint.h>

#define KM_SLOT0_ADDR   0x08080600u
#define KM_SLOT1_ADDR   0x08080AF0u
#define KM_SLOT_WORDS   316u
#define KM_MAGIC        0x324A4D44u /* "DMJ2" */
#define KM_MAGIC_FMT1   0x314A4D44u /* "DMJ1": an old format-1 slot; slot 0 may be overwritten */
#define KM_COMMIT       0x54494D43u /* "CMIT" */
#define KM_SAVE_DELAY_MS 500u

/* FNV-1a over the generation, then the 312 payload words (1,248 bytes, words little-endian as in RAM), each
 * least-significant byte first. */
uint32_t keymap_store_checksum(uint32_t generation, const void *payload);

/* Key-task start: RAM <- defaults (combos and macros zeroed), then the newer valid slot if there is one. */
void keymap_store_load(void);

/* A Vial command changed the RAM image: restart the 500 ms save timer. USB task. */
void keymap_store_changed(uint32_t now);

/* USB task, once per pass: timer, slot choice, and at most one save step (eeprom.md "Save protocol"). */
void keymap_store_service(uint32_t now);

/* For tests and diagnostics. */
int keymap_store_active_slot(void);       /* -1 none */
uint32_t keymap_store_generation(void);
bool keymap_store_busy(void);              /* a save is pending or in progress */

#endif /* KEYS_KEYMAP_STORE_H */
