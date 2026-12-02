/*
 * VIA keycode <-> stored keycode translation (archived-docs/20261202/spec/vial.md 5). Part of the EEPROM format: checked against
 * vial.md 5.4's whole-table SHA-256 hashes by firmware/tests.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef VIAL_TRANSLATE_H
#define VIAL_TRANSLATE_H

#include <stdint.h>

uint32_t via_to_stored(uint16_t via);
uint16_t stored_to_via(uint32_t stored);

#endif /* VIAL_TRANSLATE_H */
