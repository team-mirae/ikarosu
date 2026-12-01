/*
 * Weak defaults for keys/output.h: no hybrid module (USB output, USB power, Bluetooth codes do nothing).
 *
 * SPDX-License-Identifier: MIT
 */
#include "output.h"

__attribute__((weak)) bool output_is_bluetooth(void) { return false; }
__attribute__((weak)) bool output_on_battery(void) { return false; }
__attribute__((weak)) bool output_hybrid_powered(void) { return true; }
__attribute__((weak)) void output_bluetooth_key(uint16_t code) { (void)code; }
__attribute__((weak)) void output_toggle(void) {}
__attribute__((weak)) void output_key_pressed(uint16_t code) { (void)code; }
__attribute__((weak)) bool output_bluetooth_keyboard(const kb_report_t *r)
{
    (void)r;
    return true;
}
__attribute__((weak)) bool output_bluetooth_consumer(uint16_t usage)
{
    (void)usage;
    return true;
}
__attribute__((weak)) bool output_led_override(unsigned led, uint32_t now_ms, bool *on)
{
    (void)led;
    (void)now_ms;
    (void)on;
    return false;
}
__attribute__((weak)) uint32_t output_led_period_ms(void) { return 250u; }
