/*
 * USB descriptors, byte-exact per usb.md 4 (main and recovery), and the build manifest (usb.md 4.5).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef USB_DESCRIPTORS_H
#define USB_DESCRIPTORS_H

#include <stdint.h>

const uint8_t *usb_desc_device(void);                      /* 18 bytes */
const uint8_t *usb_desc_configuration(uint16_t *len);      /* 91 (recovery) / 123 (main) */
const uint8_t *usb_desc_report(uint8_t itf, uint16_t *len); /* NULL for an interface that doesn't exist */
/* String descriptor `index` as UTF-16LE into buf (max 64 bytes incl. header); returns its length, 0 = none (STALL). */
uint16_t usb_desc_string(uint8_t index, uint16_t buf[32]);
/* Keeps the 63-byte manifest in the image (it is read only by the CLI). */
const void *usb_manifest(void);

#endif /* USB_DESCRIPTORS_H */
