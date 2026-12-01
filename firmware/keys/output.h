/*
 * Output selection and the Bluetooth hooks: the seam between keys/usb and the hybrid module (hybrid.md).
 *
 * Every function here has a weak default in keys/output_weak.c that describes a keyboard without the hybrid
 * module: output is always USB, power is always USB, Bluetooth keycodes do nothing, no LED overrides. The
 * hybrid module plugs in by defining the strong versions; nothing in keys/, usb/ or vial/ needs to change.
 *
 * Who calls what (all in task context, never from an interrupt):
 *
 *   output_is_bluetooth()            key task (0x7E11, ANSI/tide refusal), USB task (tide refusal, LED rule),
 *                                    report producers (usb.md 8.1: Bluetooth diversion)
 *   output_on_battery()              USB task (usb.md 9.3 teardown), LED rule
 *   output_hybrid_powered()          LED rule ("power saving active", indicators.md 4)
 *   output_bluetooth_key(code)       key task, on press of 0x7E02-0x7E10 (keys.md 8; the key's release is
 *                                    claimed and does nothing)
 *   output_toggle()                  key task, on press of 0x7E11 when output is Bluetooth, on either power
 *                                    source: sets the output choice to USB (hybrid.md 4 "Toggle output")
 *   output_key_pressed(code)         key task, on every press of 0x7E02-0x7E11 before it acts (the request log,
 *                                    usb.md 7.5 sub 0x06)
 *   output_bluetooth_keyboard(r)     report producers while output is Bluetooth: the modifier byte and the six
 *   output_bluetooth_consumer(u)     slots / one consumer usage go to the radio instead of USB (the USB queue
 *                                    and its latest-state copies are not touched). Return false if not sent.
 *   output_led_override(i, t, &on)   key task's LED refresh, rule 2 of indicators.md 4 (hybrid.md 10): return
 *                                    true and set *on to decide LED i, false to leave it to the next rule
 *   output_led_period_ms()           key task: the refresh period hybrid wants (indicators.md 5): 50 while OFF
 *                                    or animating, 1000 while asleep, otherwise 250
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef KEYS_OUTPUT_H
#define KEYS_OUTPUT_H

#include <stdbool.h>
#include <stdint.h>

#include "keys_report.h"

bool output_is_bluetooth(void);
bool output_on_battery(void);
bool output_hybrid_powered(void);
void output_bluetooth_key(uint16_t code);
void output_toggle(void);
void output_key_pressed(uint16_t code);
bool output_bluetooth_keyboard(const kb_report_t *r);
bool output_bluetooth_consumer(uint16_t usage);
bool output_led_override(unsigned led, uint32_t now_ms, bool *on);
uint32_t output_led_period_ms(void);

#endif /* KEYS_OUTPUT_H */
