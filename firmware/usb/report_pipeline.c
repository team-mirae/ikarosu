/*
 * Report pipeline (usb.md 7.1, 7.2, 8). One FIFO for keyboard and consumer entries keeps presses and releases in
 * order; the latest keyboard state and consumer usage are kept for resync and GET_REPORT.
 *
 * SPDX-License-Identifier: MIT
 */
#include "report_pipeline.h"

#include <string.h>

#include "hid_class.h"
#include "keycodes.h"
#include "kuv_os.h"
#include "output.h"
#include "settings_needs.h"
#include "usb_state.h"

#if !defined(IKAROSU_VARIANT_RECOVERY)
#include "pfu_channel.h" /* tide_taken */
#endif

_Static_assert(sizeof(rp_item_t) == RP_ITEM_SIZE, "queue entry is 42 bytes (tasks.md)");
_Static_assert(sizeof(kb_report_t) <= RP_ITEM_SIZE - 1u, "keyboard state fits an entry");

static kb_report_t s_latest_kb;     /* latest keyboard state handed to USB */
static uint16_t s_latest_consumer;  /* latest consumer usage handed to USB */
static volatile bool s_resync;      /* an entry was dropped: resend the latest state */
static volatile bool s_wakeup;      /* remote wakeup requested */
static uint8_t s_active_id;         /* report ID holding a pressed consumer bit; kept until power-off */
static uint8_t s_active_mask;

/* ---- formatting (7.1, 7.2) -------------------------------------------------------------------------- */

#if !defined(IKAROSU_VARIANT_RECOVERY)
static const uint8_t LANG_KEYS[7] = {0x35, 0x8B, 0x8A, 0x88, 0x91, 0x90, 0x39};
#endif

void report_format_boot(const kb_report_t *r, uint8_t out[8], uint32_t now)
{
    out[0] = r->mods;
    out[1] = 0;
    memcpy(&out[2], r->slots, KB_SLOTS);
#if !defined(IKAROSU_VARIANT_RECOVERY)
    for (unsigned i = 2; i < 8u; i++) { /* keys a tide lease takes reach the harness only as events */
        if (out[i] && tide_taken(out[i], now)) {
            out[i] = 0;
        }
    }
#else
    (void)now;
#endif
}

void report_format_nkro(const kb_report_t *r, uint8_t out[31], uint32_t now)
{
    out[0] = 2; /* report ID */
    out[1] = 0; /* constant byte */
    memcpy(&out[2], r->bitmap, KB_BITMAP_BYTES);
    out[2 + 28] |= r->mods; /* usages 0xE0-0xE7 */
#if !defined(IKAROSU_VARIANT_RECOVERY)
    for (unsigned i = 0; i < sizeof LANG_KEYS; i++) {
        uint8_t u = LANG_KEYS[i];
        if (tide_taken(u, now)) {
            out[2 + (u >> 3)] &= (uint8_t)~(1u << (u & 7u));
        }
    }
#else
    (void)now;
#endif
}

bool report_consumer_map(uint16_t usage, uint8_t *id, uint8_t *mask)
{
    static const uint16_t R1[8] = {0x06F, 0x070, 0x030, 0x0B7, 0x0E2, 0x0E9, 0x0EA, 0x0B8};
    static const uint16_t R3[8] = {0x223, 0x18A, 0x192, 0x183, 0x194, 0x22A, 0x0CD, 0x0B6};
    for (unsigned i = 0; i < 8u; i++) {
        if (usage == R1[i]) {
            *id = 1;
            *mask = (uint8_t)(1u << i);
            return true;
        }
    }
    for (unsigned i = 0; i < 8u; i++) {
        if (usage == R3[i]) {
            *id = 3;
            *mask = (uint8_t)(1u << i);
            return true;
        }
    }
    if (usage == 0x0B5u) {
        *id = 4;
        *mask = 1;
        return true;
    }
    return false;
}

uint8_t report_consumer_active_id(void) { return s_active_id; }

/* ---- producing (8.2) -------------------------------------------------------------------------------- */

static bool power_saving_effective(void)
{
#if defined(IKAROSU_VARIANT_RECOVERY)
    return settings_power_saving();
#else
    return output_on_battery() && settings_power_saving(); /* main: never on USB power */
#endif
}

static bool enqueue(const rp_item_t *item)
{
    if (usb_state_suspended() && (!power_saving_effective() || usb_state_remote_wakeup_armed())) {
        s_wakeup = true; /* signalled by the USB task, which owns the device stack */
        rp_notify_usb_task();
    }
    if (!usb_state_mounted() || usb_state_suspended()) {
        return true; /* not queued; the latest state is re-sent at mount/resume */
    }
    for (unsigned i = 0; i < RP_ENQUEUE_TRIES; i++) {
        if (rp_queue_send(item, 1u)) {
            rp_notify_usb_task();
            return true;
        }
        if (!usb_state_mounted() || usb_state_suspended()) {
            return true;
        }
    }
    s_resync = true; /* the host stopped polling: drop, resend the final state later */
    rp_notify_usb_task();
    return false;
}

bool report_keyboard(const kb_report_t *r)
{
    if (output_is_bluetooth()) {
        return output_bluetooth_keyboard(r);
    }
    rp_item_t item;
    memset(&item, 0, sizeof item);
    item.kind = RP_KIND_KEYBOARD;
    memcpy(item.data, r, sizeof *r);
    KUV_CRITICAL_ENTER();
    s_latest_kb = *r;
    KUV_CRITICAL_EXIT();
    return enqueue(&item);
}

bool report_consumer(uint16_t usage)
{
    if (output_is_bluetooth()) {
        return output_bluetooth_consumer(usage);
    }
    rp_item_t item;
    memset(&item, 0, sizeof item);
    item.kind = RP_KIND_CONSUMER;
    item.data[0] = (uint8_t)usage;
    item.data[1] = (uint8_t)(usage >> 8);
    KUV_CRITICAL_ENTER();
    s_latest_consumer = usage;
    KUV_CRITICAL_EXIT();
    return enqueue(&item);
}

bool report_take_wakeup_request(void)
{
    bool w = s_wakeup;
    s_wakeup = false;
    return w;
}

/* ---- sending (8.3, 7.2) ----------------------------------------------------------------------------- */

static uint8_t keyboard_itf(void)
{
#if defined(IKAROSU_VARIANT_RECOVERY)
    return ITF_KEYBOARD;
#else
    return hidc_protocol(ITF_KEYBOARD) == HID_PROTOCOL_BOOT_MODE ? ITF_KEYBOARD : ITF_MEDIA;
#endif
}

/* One consumer event; true when it is complete (7.2). A release of the active ID that went out keeps the event
 * pending only for its press, which is not repeated with the release. */
static bool consumer_step(uint16_t usage)
{
    uint8_t id = 0, mask = 0;
    if (usage && !report_consumer_map(usage, &id, &mask)) {
        return true; /* not in the stock descriptor: dropped, counts as sent */
    }
    if (s_active_id && s_active_id != id) {
        uint8_t rel[2] = {s_active_id, 0};
        if (!hidc_send(ITF_MEDIA, rel, sizeof rel)) {
            return false;
        }
        s_active_id = id;
        s_active_mask = 0;
        return id == 0; /* a press goes out on the next pass (the endpoint is busy now) */
    }
    s_active_id = id;
    if (!id) {
        return true; /* release with no active ID: nothing */
    }
    uint8_t rep[2] = {id, mask};
    if (!hidc_ready(ITF_MEDIA) || !hidc_send(ITF_MEDIA, rep, sizeof rep)) {
        return false;
    }
    s_active_mask = mask;
    return true;
}

void report_resync(void)
{
    rp_item_t kb, cu;
    memset(&kb, 0, sizeof kb);
    memset(&cu, 0, sizeof cu);
    KUV_SUSPEND_ALL(); /* producers are tasks: none runs meanwhile */
    kb.kind = RP_KIND_KEYBOARD;
    memcpy(kb.data, &s_latest_kb, sizeof s_latest_kb);
    cu.kind = RP_KIND_CONSUMER;
    cu.data[0] = (uint8_t)s_latest_consumer;
    cu.data[1] = (uint8_t)(s_latest_consumer >> 8);
    rp_queue_reset();
    (void)rp_queue_send(&kb, 0);
    (void)rp_queue_send(&cu, 0);
    KUV_RESUME_ALL();
}

void report_usb_service(uint32_t now)
{
    if (s_resync && rp_queue_empty()) {
        s_resync = false;
        report_resync();
    }
    if (!usb_state_mounted() || usb_state_suspended()) {
        return;
    }
    rp_item_t item;
    if (!rp_queue_peek(&item)) {
        return;
    }
    if (item.kind == RP_KIND_KEYBOARD) {
        kb_report_t r;
        memcpy(&r, item.data, sizeof r);
        uint8_t itf = keyboard_itf();
        if (!hidc_ready(itf)) {
            return; /* the IN endpoint of the interface it goes out on (deliberate difference) */
        }
        bool sent;
        if (itf == ITF_KEYBOARD) {
            uint8_t b[8];
            report_format_boot(&r, b, now);
            sent = hidc_send(ITF_KEYBOARD, b, sizeof b);
        } else {
            uint8_t n[31];
            report_format_nkro(&r, n, now);
            sent = hidc_send(ITF_MEDIA, n, sizeof n);
        }
        if (sent) {
            rp_queue_pop();
        }
    } else {
        if (!hidc_ready(ITF_MEDIA)) {
            return;
        }
        if (consumer_step((uint16_t)(item.data[0] | item.data[1] << 8))) {
            rp_queue_pop();
        }
    }
}

/* ---- GET_REPORT (usb.md 6; deliberate difference: real contents) ------------------------------------ */

uint16_t report_get(uint8_t itf, uint8_t report_id, uint8_t *buf, uint16_t max, uint32_t now)
{
    uint8_t tmp[31];
    uint16_t n = 0;
    kb_report_t r;
    KUV_CRITICAL_ENTER();
    r = s_latest_kb;
    KUV_CRITICAL_EXIT();
    if (itf == ITF_KEYBOARD && report_id == 0) {
        report_format_boot(&r, tmp, now);
        n = 8;
    } else if (itf == ITF_MEDIA && report_id == 2) {
        report_format_nkro(&r, tmp, now);
        n = 31;
    } else if (itf == ITF_MEDIA && (report_id == 1 || report_id == 3 || report_id == 4)) {
        tmp[0] = report_id;
        tmp[1] = s_active_id == report_id ? s_active_mask : 0;
        n = 2;
    } else {
        return 0; /* STALL */
    }
    if (n > max) {
        n = max;
    }
    memcpy(buf, tmp, n);
    return n;
}

void report_state_clear(void)
{
    memset(&s_latest_kb, 0, sizeof s_latest_kb);
    s_latest_consumer = 0;
    s_resync = false;
    s_wakeup = false;
    s_active_id = 0;
    s_active_mask = 0;
}

/* ---- the FreeRTOS queue (target) --------------------------------------------------------------------- */
#ifndef KUV_HOST
#include "app.h"

_Static_assert(sizeof(rp_item_t) == sizeof(hid_report_item_t), "same entry as core/app.h");

bool rp_queue_send(const rp_item_t *item, uint32_t wait_ms)
{
    return xQueueSend(hid_report_queue, item, (TickType_t)wait_ms) == pdTRUE;
}
bool rp_queue_peek(rp_item_t *item) { return xQueuePeek(hid_report_queue, item, 0) == pdTRUE; }
void rp_queue_pop(void)
{
    rp_item_t dummy;
    (void)xQueueReceive(hid_report_queue, &dummy, 0);
}
void rp_queue_reset(void) { (void)xQueueReset(hid_report_queue); }
bool rp_queue_empty(void) { return uxQueueMessagesWaiting(hid_report_queue) == 0; }
void rp_notify_usb_task(void)
{
    if (usb_task_handle) {
        xTaskNotifyGive(usb_task_handle);
    }
}
#endif
