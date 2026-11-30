/*
 * Keyboard and consumer reports to the host (usb.md 7.1, 7.2, 8): the producer side (any task; keys_report.h),
 * the USB task's sending side, resync, and the current contents for GET_REPORT.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef USB_REPORT_PIPELINE_H
#define USB_REPORT_PIPELINE_H

#include <stdbool.h>
#include <stdint.h>

#include "keys_report.h"

#define RP_KIND_KEYBOARD 1u
#define RP_KIND_CONSUMER 2u
#define RP_ITEM_SIZE     42u

/* One queue entry: kind + a full keyboard state, or a consumer usage (little-endian). */
typedef struct {
    uint8_t kind;
    uint8_t data[RP_ITEM_SIZE - 1u];
} rp_item_t;

#define RP_ENQUEUE_TRIES 8u /* x up to 1 ms each (usb.md 8.2) */

/* ---- USB task side ---------------------------------------------------------------------------------- */

/* 8.3: resync if pending and the queue is empty; then send at most one entry. */
void report_usb_service(uint32_t now);
/* 8.4: empty the queue, queue the latest keyboard state and consumer usage. Mount and resume. */
void report_resync(void);
/* A producer asked for remote wakeup while suspended (8.2 step 1); the USB task signals it. */
bool report_take_wakeup_request(void);
/* GET_REPORT (usb.md 6). */
uint16_t report_get(uint8_t itf, uint8_t report_id, uint8_t *buf, uint16_t max, uint32_t now);
/* Power-on state: nothing pressed, no active consumer ID (tasks.md startup "clear the report state"). */
void report_state_clear(void);

/* ---- formatting (host-tested) ----------------------------------------------------------------------- */

void report_format_boot(const kb_report_t *r, uint8_t out[8], uint32_t now);
void report_format_nkro(const kb_report_t *r, uint8_t out[31], uint32_t now);
/* usb.md 7.2: report 1's table, then 3's, then 4 (0x0B5). False if not mapped. */
bool report_consumer_map(uint16_t usage, uint8_t *id, uint8_t *mask);
/* For tests: the "keep the active ID" state. */
uint8_t report_consumer_active_id(void);

/* ---- queue, provided by the target (FreeRTOS hid_report_queue) or by the host harness --------------- */
bool rp_queue_send(const rp_item_t *item, uint32_t wait_ms);
bool rp_queue_peek(rp_item_t *item);
void rp_queue_pop(void);
void rp_queue_reset(void);
bool rp_queue_empty(void);
void rp_notify_usb_task(void);

#endif /* USB_REPORT_PIPELINE_H */
