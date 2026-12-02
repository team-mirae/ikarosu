/*
 * Keymap tables (keys.md 3.1, 11; eeprom.md key index table).
 *
 * SPDX-License-Identifier: MIT
 */
#include "keymap.h"

#include <string.h>

#include "keymap_default.h"
#if !defined(IKAROSU_VARIANT_RECOVERY)
#include "vial_translate.h"
#endif

/* Key index of each matrix position (eeprom.md "Keymap slots" table), -1 = no key. */
static const int8_t KEY_INDEX[MATRIX_ROW_COUNT][MATRIX_COL_COUNT] = {
    /* row 0 */ {29, 59, 31, 30, 32, 33, 34, 35, 37, 38, 39, 36, 40, 28, 41},
    /* row 1 */ {-1, 57, -1, 58, -1, -1, 61, -1, 63, 64, 65, 62, 66, 68, 67},
    /* row 2 */ {15, -1, 17, 16, 18, 19, 20, 21, 23, 24, 25, 22, 26, 14, 27},
    /* row 3 */ {42, 60, 44, 43, 45, 46, 47, 48, 50, 51, 52, 49, 53, 55, 54},
    /* row 4 */ {0, 56, 2, 1, 3, 4, 5, 6, 8, 9, 10, 7, 11, 13, 12},
};

int key_index(unsigned row, unsigned col)
{
    if (row >= MATRIX_ROW_COUNT || col >= MATRIX_COL_COUNT) {
        return KEY_NONE;
    }
    return KEY_INDEX[row][col];
}

void key_position(unsigned k, uint8_t *row, uint8_t *col)
{
    for (unsigned r = 0; r < MATRIX_ROW_COUNT; r++) {
        for (unsigned c = 0; c < MATRIX_COL_COUNT; c++) {
            if (KEY_INDEX[r][c] == (int)k) {
                *row = (uint8_t)r;
                *col = (uint8_t)c;
                return;
            }
        }
    }
    *row = 0xFF;
    *col = 0xFF;
}

#if defined(IKAROSU_VARIANT_RECOVERY)

uint32_t keymap_get(unsigned layer, unsigned k)
{
    if (layer >= KEYMAP_LAYERS || k >= KEY_COUNT) {
        return KC_TRANSPARENT;
    }
    return keymap_default_recovery[layer][k];
}

#else

keymap_image_t keymap_ram;

uint32_t keymap_get(unsigned layer, unsigned k)
{
    if (layer >= KEYMAP_LAYERS || k >= KEY_COUNT) {
        return KC_TRANSPARENT;
    }
    return *(volatile const uint32_t *)&keymap_ram.keys[layer][k];
}

void keymap_set(unsigned layer, unsigned k, uint32_t code)
{
    if (layer < KEYMAP_LAYERS && k < KEY_COUNT) {
        *(volatile uint32_t *)&keymap_ram.keys[layer][k] = code;
    }
}

/* Main's defaults are kept as VIA codes (keymap_default.h) and converted here. */
static uint32_t default_code(unsigned layer, unsigned k) { return via_to_stored(keymap_default_main_via[layer][k]); }

void keymap_default_image(keymap_image_t *out)
{
    for (unsigned l = 0; l < KEYMAP_LAYERS; l++) {
        for (unsigned k = 0; k < KEY_COUNT; k++) {
            out->keys[l][k] = default_code(l, k);
        }
    }
    memset(out->combos, 0, sizeof out->combos);
    memset(out->macros, 0, sizeof out->macros);
}

bool keymap_reset_defaults(void)
{
    bool changed = false;
    for (unsigned l = 0; l < KEYMAP_LAYERS; l++) {
        for (unsigned k = 0; k < KEY_COUNT; k++) {
            uint32_t code = default_code(l, k);
            if (keymap_ram.keys[l][k] != code) {
                keymap_set(l, k, code);
                changed = true;
            }
        }
    }
    for (unsigned i = 0; i < sizeof keymap_ram.combos; i++) {
        changed |= keymap_ram.combos[i] != 0;
        keymap_ram.combos[i] = 0;
    }
    for (unsigned i = 0; i < sizeof keymap_ram.macros; i++) {
        changed |= keymap_ram.macros[i] != 0;
        keymap_ram.macros[i] = 0;
    }
    return changed;
}

void keymap_load_defaults(void)
{
    keymap_default_image(&keymap_ram);
}

#endif
