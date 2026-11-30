/*
 * USB device state other modules read (usb.md 10): mounted, suspended, remote wakeup armed, and whether USB power
 * saving applies now. Written by the USB task's device-stack callbacks only.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef USB_STATE_H
#define USB_STATE_H

#include <stdbool.h>

bool usb_state_mounted(void);
bool usb_state_suspended(void);
bool usb_state_remote_wakeup_armed(void);

/* "USB power saving applies" (tasks.md scan loop step 4, usb.md 10, indicators.md 4): the setting is effective
 * (recovery: settings record flag; main: never on USB power), on USB power with USB output, and the host is gone
 * or suspended without remote wakeup armed. For the scan task's power-saving sleep. */
bool usb_power_saving_applies(void);

/* The LED rule's "power saving active" (indicators.md 4): effective setting, not mounted or suspended, USB power,
 * USB output, hybrid powered. Always false in main. */
bool usb_power_saving_leds_off(void);

#endif /* USB_STATE_H */
