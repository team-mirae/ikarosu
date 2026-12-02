/*
 * Vial/VIA channel (main build; archived-docs/20261202/spec/vial.md): the unlock gate and every command.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef VIAL_VIAL_H
#define VIAL_VIAL_H

#include <stdbool.h>
#include <stdint.h>

#define VIAL_REPORT_LEN 32u

/* One 32-byte request (vial.md 3). Fills `resp` and returns true when there is a reply; false only for the
 * bootloader jump (0x0B), which resets before replying. `now` = tick ms. Runs in the USB task. */
bool vial_handle(const uint8_t *req, uint8_t *resp, uint32_t now);

/* The gate (vial.md 6): answers the request itself (true) or lets the command run (false). */
bool vial_gate(const uint8_t *req, uint8_t *resp, uint32_t now);

/* ---- Provided by the glue (usb task on target, harness on host) ------------------------------------ */

/* MCU reset (VIA 0x0B): platform_reboot(). */
void vial_hook_reset(void);

#endif /* VIAL_VIAL_H */
