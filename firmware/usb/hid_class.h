/*
 * ikarosu's HID class driver for TinyUSB (usb.md 5, 6, 7.3): the four HID interfaces with their endpoints, the
 * class requests, and the hold-off of the Vial OUT endpoint while a reply waits. Replaces TinyUSB's own HID class
 * (CFG_TUD_HID 0), which re-arms every OUT endpoint at once and has no GET_REPORT contents.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef USB_HID_CLASS_H
#define USB_HID_CLASS_H

#include <stdbool.h>
#include <stdint.h>

#define ITF_KEYBOARD 0u
#define ITF_MEDIA    1u
#define ITF_VENDOR   2u
#define ITF_VIAL     3u
#define ITF_COUNT    4u

#define HID_PROTOCOL_BOOT_MODE   0u
#define HID_PROTOCOL_REPORT_MODE 1u

#define HID_RTYPE_INPUT   1u
#define HID_RTYPE_OUTPUT  2u
#define HID_RTYPE_FEATURE 3u

/* USB task only. */
bool hidc_ready(uint8_t itf);                               /* configured and the IN endpoint is free */
bool hidc_send(uint8_t itf, const void *buf, uint16_t len); /* start an IN transfer from `buf` */

/* The control-transfer buffer: HID GET_REPORT / SET_REPORT data, and the string descriptors (usb_task.c). One
 * control transfer runs at a time (a new SETUP ends the previous one), so the two never overlap. */
typedef union {
    uint8_t b[64];
    uint16_t h[32];
} hidc_ctrl_t;
extern hidc_ctrl_t hidc_ctrl;
uint8_t hidc_protocol(uint8_t itf);                         /* SET_PROTOCOL value; Report after reset */
void hidc_out_resume(uint8_t itf);                          /* re-arm a held-off OUT endpoint */

/* ---- Callbacks into the application (usb_task.c) ----------------------------------------------------- */

/* Output data: interrupt OUT (report id 0, type Output) or control SET_REPORT (id stripped as usb.md 6 says).
 * Return true to re-arm the OUT endpoint now; false holds it off (NAK) until hidc_out_resume. */
bool usb_app_output(uint8_t itf, uint8_t report_id, uint8_t type, const uint8_t *buf, uint16_t len);
/* SET_REPORT would be refused now (Vial reply pending): STALL it. */
bool usb_app_output_blocked(uint8_t itf);
/* GET_REPORT contents (with the report ID byte first where the interface uses IDs); 0 = STALL. */
uint16_t usb_app_get_report(uint8_t itf, uint8_t report_id, uint8_t type, uint8_t *buf, uint16_t max);
/* An IN transfer finished. */
void usb_app_in_complete(uint8_t itf);

#endif /* USB_HID_CLASS_H */
