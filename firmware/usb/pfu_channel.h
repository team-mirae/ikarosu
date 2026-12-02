/*
 * The PFU vendor channel on interface 2 (usb.md 7.4): request intake, reply queue, the E0 handoff to PFU's
 * updater, and (main) bada-tide on the same channel. USB task only, except tide_key_sent / tide_sync.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef USB_PFU_CHANNEL_H
#define USB_PFU_CHANNEL_H

#include <stdbool.h>
#include <stdint.h>

#define PFU_HANDOFF_DELAY_MS 50u

/* One output report on EP 0x04 or control SET_REPORT on interface 2. Dropped without a reply while replies are
 * queued or a handoff is pending. */
void pfu_channel_request(const uint8_t *buf, uint16_t len, uint32_t now);

/* Send queued replies while EP 0x83 is free (each completion and each USB task pass). */
void pfu_channel_flush(void);

/* USB task pass, step 5: flush; perform the E0 handoff once all replies are sent and >= 50 ms have passed since
 * the request was handled. Does not return when it hands off. */
void pfu_channel_service(uint32_t now);

/* For tests: replies still queued, handoff pending. */
unsigned pfu_channel_queued(void);
bool pfu_channel_handoff_pending(void);
void pfu_channel_reset(void);
/* Drop queued replies (bus reset, unplug): the host that asked is gone. A pending E0 handoff stays pending. */
void pfu_channel_drop_replies(void);

#if !defined(IKAROSU_VARIANT_RECOVERY)
/* main: one bada-tide event when the channel is idle (no replies, no handoff), mounted and EP 0x83 free. */
void tide_flush_events(uint32_t now);
/* main: a key the keyboard sent (keys.md 6.2); queued as an event if it is a language key and a lease holds. */
void tide_key_sent(uint16_t usage, bool pressed, uint8_t mods, uint32_t now);
/* main: refuse tide while ANSI mode is on or output goes to Bluetooth (docs/tide.md). */
void tide_sync(void);
/* main: is this usage taken by a tide lease (left out of the USB keyboard reports, usb.md 7.1)? */
bool tide_taken(uint8_t usage, uint32_t now);
#endif

/* ---- Provided by the platform glue (usb_task.c on target, harness on host) -------------------------- */

uint8_t pfu_hook_dip(void);                      /* DIP state now, bit i = SW(i+1) ON */
bool pfu_hook_ep_ready(void);                    /* mounted and EP 0x83 free */
bool pfu_hook_send(const uint8_t report[64]);    /* queue one 64-byte input report on EP 0x83 */

#endif /* USB_PFU_CHANNEL_H */
