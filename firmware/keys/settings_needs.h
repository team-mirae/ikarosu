/*
 * What keys/ and usb/ need from the settings record (eeprom.md, "Settings record"), until firmware/scan's
 * settings_record.{c,h} provides it. Weak stubs (keys/settings_weak.c) return the record's defaults, which are
 * also what a unit without a valid record gets. The main thread reconciles these with settings_record.h: either
 * settings_record.c defines these three functions, or this header is replaced by an include of its accessors.
 *
 *   settings_led_mode(i)       LED mode of LED i (0 blue, 1 orange), 0-4; byte 330 / 331 low nibble, values
 *                              above 4 keep the default. Default 2 (Caps Lock) / 3 (Fn). indicators.md 3.
 *   settings_power_saving()    "power saving" (byte 318 bit 7), default on. Used only in the recovery variant
 *                              (usb.md 9.4/10, indicators.md 4); main never power-saves on USB power.
 *   settings_save_service(t)   main: the settings-record save (500 ms after a change, eeprom.md "Save"), run
 *                              by the USB task each pass (tasks.md USB loop step 6), on battery too. Returns
 *                              true while a save is being written (the task then waits 1 ms). Default: false.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef KEYS_SETTINGS_NEEDS_H
#define KEYS_SETTINGS_NEEDS_H

#include <stdbool.h>
#include <stdint.h>

uint8_t settings_led_mode(unsigned led);
bool settings_power_saving(void);
bool settings_save_service(uint32_t now_ms);

#endif /* KEYS_SETTINGS_NEEDS_H */
