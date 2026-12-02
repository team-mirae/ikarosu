/*
 * The stored 32-bit keycode form (archived-docs/20261202/spec/keys.md section 4). In the main build this is also the EEPROM
 * keymap-slot format (eeprom.md, "Keymap slots"), so these values are an external interface.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef KEYS_KEYCODES_H
#define KEYS_KEYCODES_H

#include <stdint.h>

/* Variant: IKAROSU_VARIANT_MAIN (default) or IKAROSU_VARIANT_RECOVERY, set by the build. */
#if !defined(IKAROSU_VARIANT_MAIN) && !defined(IKAROSU_VARIANT_RECOVERY)
#define IKAROSU_VARIANT_MAIN 1
#endif

#define KC_TRANSPARENT   0x00000000u /* fall through to the next active layer */
#define KC_NO_KEY        0x40000000u /* Vial's KC_NO: stops the fall-through, does nothing (settled 2026-12-01) */

#define KC_CLASS(c)      ((uint32_t)(c) >> 24)
#define KC_CLASS_PLAIN   0x00u       /* usages, modifiers, reset, custom, RGB, MIDI ... (low 16 bits) */
#define KC_CLASS_MODKEY  0x01u       /* 0100MMKK: modifier mask MM + usage KK ("LSFT(kc)") */
#define KC_CLASS_ONESHOT 0x02u       /* 02xxxxxx: stored only, does nothing */
#define KC_CLASS_TG      0x08u       /* 080000LL */
#define KC_CLASS_TO      0x0Cu       /* 0C0000LL */
#define KC_CLASS_DF      0x0Du       /* 0D0000LL */
#define KC_CLASS_MO      0x10u       /* 100000LL */
#define KC_CLASS_CONSUMER 0x20u      /* 2000UUUU */

#define KC_MO(l)         (0x10000000u | (uint32_t)(l))
#define KC_TG(l)         (0x08000000u | (uint32_t)(l))
#define KC_TO(l)         (0x0C000000u | (uint32_t)(l))
#define KC_DF(l)         (0x0D000000u | (uint32_t)(l))
#define KC_CONSUMER(u)   (0x20000000u | (uint32_t)(u))
#define KC_MODKEY(m, k)  (0x01000000u | ((uint32_t)(m) << 8) | (uint32_t)(k))

#define KC_RESET         0x00007C00u /* "bootloader": an immediate MCU reset on press */

/* Custom keycodes (keys.md 8): VIA "user" codes in the order of the Vial definition's customKeycodes. */
#define KC_CUSTOM_FIRST  0x7E00u
#define KC_BT_FIRST      0x7E02u     /* BT Select 1 ... */
#define KC_BT_LAST       0x7E10u     /* ... BT / USB toggle: the Bluetooth hook (hybrid.md, keys/output.h) */
#define KC_OUTPUT_USB    0x7E11u     /* main: output choice back to USB if Bluetooth (hybrid.md 4) */
#define KC_ANSI_MODE     0x7E12u     /* main: enter ANSI mode */

/* HID usage pages 0x07 numbers used by key processing */
#define HID_KEY_ESCAPE   0x29u
#define HID_KEY_GRAVE    0x35u       /* 半角/全角 */
#define HID_KEY_CAPS     0x39u
#define HID_KEY_INT2     0x88u       /* カタカナ/ひらがな */
#define HID_KEY_INT4     0x8Au       /* 変換 */
#define HID_KEY_INT5     0x8Bu       /* 無変換 */
#define HID_KEY_LANG1    0x90u       /* かな */
#define HID_KEY_LANG2    0x91u       /* 英数 */
#define HID_MOD_FIRST    0xE0u
#define HID_MOD_LSHIFT   0xE1u
#define HID_MOD_RSHIFT   0xE5u
#define HID_MOD_LAST     0xE7u

#define MOD_BIT_LSHIFT   0x02u

/* Layers in the keymap (keys.md 11): 4 in main, 2 in recovery. The layer state itself covers 0-15. */
#if defined(IKAROSU_VARIANT_RECOVERY)
#define KEYMAP_LAYERS    2u
#else
#define KEYMAP_LAYERS    4u
#endif
#define KEY_COUNT        69u
#define KEY_NONE         (-1)
#define MATRIX_ROW_COUNT 5u
#define MATRIX_COL_COUNT 15u

#endif /* KEYS_KEYCODES_H */
