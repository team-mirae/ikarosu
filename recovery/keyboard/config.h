#ifndef CONFIG_H
#define CONFIG_H
/*
 * ikarosu recovery image configuration.
 * Derived from aroum/dmk keyboards/hhkb/config.h (MIT License, Copyright (c) aroum).
 * Changes: VIA/Vial, debug console and optional features off; fixed generated keymap;
 * stock PFU USB identity (see modules/pfu).
 */

/* ikarosu: stock PFU USB identity (modules/pfu) instead of dmk descriptors. */
#define IKAROSU_USB 1
#define VIAL_KEYBOARD_NAME "HHKB Professional"
#define VIAL_PRODUCT_ID 0x4014
#define VIA_PROTOCOL_MATRIX_ROWS 5
#ifdef HHKB_JIS
#define VIA_FIXED_LAYOUT_OPTIONS 1U
#else
#define VIA_FIXED_LAYOUT_OPTIONS 0U
#endif
/* ikarosu recovery: VIA off. */
#ifndef NO_HOLD_TAP
#define NO_HOLD_TAP
#endif
#ifndef NO_ONESHOT
#define NO_ONESHOT
#endif
#ifndef NO_COMBOS
#define NO_COMBOS
#endif
#ifndef NO_MACROS
#define NO_MACROS
#endif
#ifndef NO_MOUSE
#define NO_MOUSE
#endif
#ifndef NO_GAMEPAD
#define NO_GAMEPAD
#endif
#ifdef HHKB_HYBRID
#define VIA_FIRMWARE_VERSION 4U
#else
#define VIA_FIRMWARE_VERSION 2U
#endif
#define DYNAMIC_KEYMAP_MAX_LAYERS 4
#ifdef VIAL
/* ikarosu main: Vial (vial.rocks, definitionless) only accepts VIA protocol 9 (vial-gui
 * SUPPORTED_VIA_PROTOCOL = [-1, 9]); dmk's default with VIA_V3 is 12, which Vial rejects. */
#define VIA_PROTOCOL_VERSION 9
#endif

/*
 * VIAL & VIA GUI Support:
 * Set to 1 (or leave #define VIAL) to enable runtime GUI keymap remap and custom EC tuning menus.
 * To completely disable Vial/VIA and save flash/RAM, comment out '#define VIAL' below:
 * // #define VIAL
 */
/* ikarosu recovery: no VIA/Vial, no debug console. */
#define CONSOLE_BUF_SIZE 128
#ifdef HHKB_JIS
#define DYNAMIC_KEYMAP_MACRO_BUFFER_SIZE 64
#else
#define DYNAMIC_KEYMAP_MACRO_BUFFER_SIZE 224
#endif

#include "pin_defs.h"

#define DEFAULT_MCU stm32l072
#define TAPPING_TERM_DEFAULT 220
#define PERMISSIVE_HOLD 1
#define HOLD_TAP_TAP_PREFERRED 0
#define QUICK_TAP_TERM 150
#define HHKB_SCAN_1KHZ 1
// #define HHKB_SCAN_DIAGNOSTICS 1

/* --- Matrix Geometry --- */
#ifdef HHKB_JIS
#define MATRIX_ROWS 5
#define NUM_ROWS 5
#define NUM_KEYS 69
#define HHKB_ROW_MASK 0x0C07U
#define HHKB_ROW_BITS {1U, 2U, 4U, 0x400U, 0x800U}
#define LAYOUT { \
    {4, 0}, {4, 3}, {4, 2}, {4, 4}, {4, 5}, {4, 6}, {4, 7}, {4, 11}, {4, 8}, {4, 9}, {4, 10}, {4, 12}, {4, 14}, {4, 13}, {2, 13}, \
    {2, 0}, {2, 3}, {2, 2}, {2, 4}, {2, 5}, {2, 6}, {2, 7}, {2, 11}, {2, 8}, {2, 9}, {2, 10}, {2, 12}, {2, 14}, {0, 13}, \
    {0, 0}, {0, 3}, {0, 2}, {0, 4}, {0, 5}, {0, 6}, {0, 7}, {0, 11}, {0, 8}, {0, 9}, {0, 10}, {0, 12}, {0, 14}, \
    {3, 0}, {3, 3}, {3, 2}, {3, 4}, {3, 5}, {3, 6}, {3, 7}, {3, 11}, {3, 8}, {3, 9}, {3, 10}, {3, 12}, {3, 14}, {3, 13}, \
    {4, 1}, {1, 1}, {1, 3}, {0, 1}, {3, 1}, {1, 6}, {1, 11}, {1, 8}, {1, 9}, {1, 10}, {1, 12}, {1, 14}, {1, 13}, \
}
#else
#define MATRIX_ROWS 4
#define NUM_ROWS 4
#define NUM_KEYS 60
#define HHKB_ROW_MASK 0x0407U
#define HHKB_ROW_BITS {1U, 2U, 4U, 0x400U}
#endif
#define MATRIX_COLS 15
#define MATRIX_REPORT_BATCH
#define QUEUE_DEF_SIZE 48
#ifdef VIAL
#define KEYBOARD_REPORT_QUEUE_LENGTH 12 /* ikarosu main: RAM for Vial */
#else
#define KEYBOARD_REPORT_QUEUE_LENGTH 16
#endif
// Keep numeric for the VIA JSON generator, which reads these defines directly.
#define NUM_COLS 15
#if MATRIX_ROWS != NUM_ROWS || MATRIX_COLS != NUM_COLS
#error "HHKB matrix dimensions must match VIA dimensions"
#endif

// {ROW, COL} coordinate mapping from physical key position to EC matrix (Duncaen / QMK)
// clang-format off
#ifndef HHKB_JIS
#define LAYOUT { \
    {1, 0}, {1, 3}, {1, 1}, {1, 2}, {1, 4}, {1, 5}, {1, 6}, {1, 7}, {1, 11}, {1, 8}, {1, 9}, {1, 10}, {1, 12}, {1, 14}, {1, 13}, \
    {2, 0}, {2, 3}, {2, 1}, {2, 2}, {2, 4}, {2, 5}, {2, 7}, {2, 11}, {2, 8}, {2, 9}, {2, 10}, {2, 12}, {2, 14}, {2, 13}, \
    {3, 0}, {3, 3}, {3, 1}, {3, 2}, {0, 5}, {2, 6}, {3, 7}, {3, 11}, {3, 8}, {3, 9}, {3, 10}, {3, 12}, {3, 14}, \
    {0, 0}, {0, 1}, {0, 2}, {3, 4}, {3, 5}, {3, 6}, {0, 7}, {0, 11}, {0, 8}, {0, 9}, {0, 12}, {0, 14}, {3, 13}, \
            {0, 3}, {0, 4},                 {0, 6},                   {0, 10}, {0, 13} \
}
#endif
#define LAYOUT_DEFAULT LAYOUT
// clang-format on

/* --- Matrix Connection Mode --- */
// Custom EC electrostatic capacitive scanning driver
#define CUSTOM_MATRIX 1
#define MATRIX_TYPE CUSTOM

/* --- Row Drive Pins --- */
// PB0, PB1, PB2, PB10

/* --- Column Select Multiplexer Pins --- */
// Dual 4051 Demux: U1 (cols 0-7, PC6) and U2 (cols 8-14, PB15)
#define HHKB_U1_PIN C6
#define HHKB_U2_PIN B15
#define HHKB_MUX_ADDR_PINS { B12, B13, B14 }

/* --- Analog & Strobe Control Pins --- */
#define HHKB_POWER_PIN     C14 // Power switch for sensor board
#define HHKB_OPAMP_EN_PIN  C7  // OpAmp enable
#define HHKB_DISCHARGE_PIN C8  // Capacitor discharge switch
#define HHKB_ADC_CHANNEL   1   // ADC1_IN1 on PA1

/* --- DIP Switches (Active Low) --- */
#define HHKB_DIP_PINS { A3, A4, A5, A6, A7, C4 }

/*
 * SW6 Operation Mode:
 * Option 1 (Emergency Recovery): Set HHKB_SW6_REBOOT_TO_BANK1 1
 *   - SW6 ON: EMERGENCY ONLY! Triggers failsafe recovery into Bank 1 by:
 *             1. Setting EEPROM status byte 0x08080348 = 0x01 (Bank 2 broken).
 *             2. Zeroing EEPROM CRC tag at 0x08080370 (invalidates Bank 2 checksum).
 *             3. Erasing the first Flash page (128 B) of Bank 2 at 0x08010000
 *                from a RAM-resident function with interrupts disabled,
 *                destroying SP and Reset vectors so Bank 1 bootloader
 *                cannot jump into Bank 2 regardless of its own validation logic.
 *             4. System reset via NVIC_SystemReset().
 *             The stock Bank 1 bootloader then stays in firmware update mode
 *             until Bank 2 is reflashed (PFU Keymap Tool or hhkb_flasher.py).
 *             NOTE: In normal operation, SW6 MUST ALWAYS BE OFF!
 *   - SW6 OFF: Normal operation; DMK boots in Bank 2.
 *
 * Option 2 (Stock Power Saving): Comment out or set HHKB_SW6_REBOOT_TO_BANK1 0
 *   - SW6 OFF: Power Saving Enabled (no key wakeup from USB suspend).
 *   - SW6 ON:  Power Saving Disabled (immediate key wakeup).
 */
#ifndef HHKB_SW6_REBOOT_TO_BANK1
#define HHKB_SW6_REBOOT_TO_BANK1 1
#endif

/* --- Status & Indicator LEDs --- */
#define LED_PINS { A8, A9 }
// HHKB module owns both LED outputs.

/* ikarosu recovery: fixed keymap, generated from archived-docs/20261202/keymap.md. */
#include "keymap_generated.h"

#endif // CONFIG_H
