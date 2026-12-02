/*
 * Diagnostic command 0xF0 on the PFU vendor channel (usb.md 7.5, revised 2026-12-01 after the hardware failure).
 * Answered only while DIP SW5 is ON (pfu_channel.c checks it per request; OFF = stock's unknown-command reply).
 * Byte-compatible with the tools/calib.py of 8082dae^.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef USB_PFU_DIAG_H
#define USB_PFU_DIAG_H

#include <stdint.h>

#define PFU_DIAG_CMD 0xF0u
#define PFU_DIP_SW5  0x10u /* pfu_hook_dip() bit 4 = SW5 ON */

/* Factory tables readable with sub 0x01: data EEPROM offsets 0x1000 .. 0x133F. */
#define PFU_DIAG_EE_FIRST 0x1000u
#define PFU_DIAG_EE_END   0x1340u
#define PFU_DIAG_EE_MAX   58u

/* ---- Provided by the scan module (scan/scan_diag.c; fakes in the USB host harness) ---------------------- */

#define PFU_DIAG_TIMING_LEN 22u
/* Value of `kind` (0-11) for stock index `index` = col * 8 + row; 0 outside the matrix. */
#define PFU_DIAG_KIND_MAX 11u
uint16_t scan_diag_value(unsigned kind, unsigned index);
/* Sub 0x03: the scan task applies the reset at the start of its next pass. */
void scan_diag_request_reset(void);
/* Sub 0x04: the 22 timing bytes (ec-scan.md "Scan timing record"). */
void scan_diag_timing(uint8_t out[PFU_DIAG_TIMING_LEN]);

/* ---- Provided by the hybrid module (hybrid/radio_record.c; fakes in the USB host harness) ------------------- */

#define PFU_DIAG_RADIO_LEN 56u
/* Sub 0x05: the radio record (usb.md 7.5), 56 bytes. */
void hyb_diag_radio_record(uint8_t out[PFU_DIAG_RADIO_LEN]);
#define PFU_DIAG_REQLOG_LEN 58u
/* Sub 0x06: the request log (usb.md 7.5), 58 bytes. */
void hyb_diag_request_log(uint8_t out[PFU_DIAG_REQLOG_LEN]);
/* Sub 0x03 clears the radio record (and its request log) too. */
void hyb_diag_radio_clear(void);

/* ---- Provided by core/rtos_hooks.c (fake in the host harnesses) ------------------------------------------ */

#define PFU_DIAG_STACKS_LEN 10u
/* Sub 0x07: unused bytes of the usb, key, scan, idle and main stacks since boot, u16 LE each. */
void rtos_stack_marks(uint8_t out[PFU_DIAG_STACKS_LEN]);

/* One 0xF0 request (`len` bytes received, at least 5) -> exactly one 64-byte reply in `out`. */
void pfu_diag_reply(const uint8_t *req, uint16_t len, uint8_t out[64]);

#endif /* USB_PFU_DIAG_H */
