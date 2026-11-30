/*
 * The keymap: key index table (keys.md 3.1 / eeprom.md), defaults (keys.md 11), and in the main build the RAM
 * copy with Vial's combos and macros (vial.md 7) that the EEPROM slots store (eeprom.md "Keymap slots").
 *
 * The RAM keymap is written by the USB task (Vial) and read by the key task without locking: entries are
 * aligned 32-bit words, so a reader sees either the old or the new value (keys.md 12).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef KEYS_KEYMAP_H
#define KEYS_KEYMAP_H

#include <stdbool.h>
#include <stdint.h>

#include "keycodes.h"

#define KEYMAP_COMBOS        8u
#define KEYMAP_COMBO_BYTES   10u
#define KEYMAP_MACRO_BYTES   64u

/* Key index 0-68 of matrix position (row, col), or KEY_NONE for the six unpopulated positions and anything
 * out of range. */
int key_index(unsigned row, unsigned col);
/* Matrix position of key index k (0-68). */
void key_position(unsigned k, uint8_t *row, uint8_t *col);

/* Stored keycode of layer l, key index k; 0 (transparent) for layers without a keymap (>= KEYMAP_LAYERS). */
uint32_t keymap_get(unsigned layer, unsigned k);

#if !defined(IKAROSU_VARIANT_RECOVERY)
/* Main: the RAM image saved in the EEPROM slots, in slot order (keymap, combos, macros). */
typedef struct {
    uint32_t keys[KEYMAP_LAYERS][KEY_COUNT];
    uint8_t combos[KEYMAP_COMBOS * KEYMAP_COMBO_BYTES];
    uint8_t macros[KEYMAP_MACRO_BYTES];
} keymap_image_t;

extern keymap_image_t keymap_ram;

/* RAM keymap <- compiled defaults; combos and macros zeroed. */
void keymap_load_defaults(void);
/* The defaults as an image. */
void keymap_default_image(keymap_image_t *out);
/* VIA "EEPROM reset": RAM <- defaults (entry by entry, aligned stores), combos and macros zeroed. Returns whether
 * anything changed (a save is scheduled only then). */
bool keymap_reset_defaults(void);
/* Write one entry (aligned word store). */
void keymap_set(unsigned layer, unsigned k, uint32_t code);
#endif

#endif /* KEYS_KEYMAP_H */
