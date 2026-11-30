/*
 * The keyboard state the key layer hands to the report pipeline (keys.md 7.1, usb.md 7.1/8.1).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef KEYS_REPORT_H
#define KEYS_REPORT_H

#include <stdbool.h>
#include <stdint.h>

#define KB_SLOTS        6u
#define KB_BITMAP_BYTES 29u /* usages 0x00-0xE7; 0xE0-0xE7 (byte 28) are filled from mods at send time */

typedef struct {
    uint8_t mods;                    /* bit 0 LCtrl ... bit 7 RGUI */
    uint8_t slots[KB_SLOTS];         /* press order, slot 1 oldest, empty slots 0 and last */
    uint8_t bitmap[KB_BITMAP_BYTES]; /* bit n%8 of byte n/8 = usage n pressed */
} kb_report_t;

/* Report pipeline entry points (usb/report_pipeline.c; the host tests provide their own). Called by the key
 * task (and any task that sends, e.g. hybrid's output release). Return false only when the entry was dropped
 * (usb.md 8.2 step 4). */
bool report_keyboard(const kb_report_t *r);
bool report_consumer(uint16_t usage);

#endif /* KEYS_REPORT_H */
