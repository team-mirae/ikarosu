/*
 * The radio link at the wire level (archived-docs/20261202/spec/hybrid.md 5): the SPI byte protocol with the nRF52832 module (the
 * radio is the SPI master), the 8-byte input packets and their queue, notifications, control requests, the
 * battery report and the attention back-off. Pure logic, compiled on the host for the tests (HYBRID_HOST); the
 * SPI1 interrupt glue is in hybrid_hw.c.
 *
 * Concurrency: link_rx() and link_tx_next() run in the SPI1 interrupt (priority 0, never preempted). Every other
 * function is called from a task and changes shared state inside LINK_LOCK()/LINK_UNLOCK() (PRIMASK on the
 * target: masks every interrupt, Cortex-M0+), or reads single bytes.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef HYBRID_LINK_H
#define HYBRID_LINK_H

#include <stdbool.h>
#include <stdint.h>

#ifdef HYBRID_HOST
#define LINK_LOCK()   uint32_t link_lock_saved_ = 0u
#define LINK_UNLOCK() ((void)link_lock_saved_)
#else
#include "cm0plus.h"
#define LINK_LOCK()   uint32_t link_lock_saved_ = cpu_irq_save()
#define LINK_UNLOCK() cpu_irq_restore(link_lock_saved_)
#endif

/* Commands from the radio (5.2) and reply bytes. */
#define LINK_CMD_HELLO      0x01u
#define LINK_CMD_POLL       0x02u
#define LINK_CMD_FOLLOW_PI  0x03u /* pair / idle follow-up */
#define LINK_CMD_BATTERY    0x05u
#define LINK_CMD_FOLLOW_SEL 0x06u /* select follow-up */
#define LINK_CMD_NOTIFY     0x83u
#define LINK_REPLY_MARKER   0xAAu
#define LINK_HELLO_REPLY    0xE5u

#define LINK_QUEUE_DEPTH    8u
#define LINK_PACKET_SIZE    8u
#define LINK_NO_SLOT        0xFFu
#define LINK_BATTERY_NONE   0xFFu

#define LINK_PROFILE_DISPLAY_MS 3000u

typedef enum { LINK_REQ_NONE = 0, LINK_REQ_SELECT, LINK_REQ_PAIR, LINK_REQ_IDLE } link_req_t;

typedef struct {
    /* Radio protocol */
    bool hello;                 /* "hello seen": never cleared until reset */
    uint8_t req;                /* link_req_t: at most one control request */
    uint8_t req_slot;
    bool req_polled;
    bool req_stale;             /* request log: this request was logged as pending > 10 s */
    uint32_t req_since;         /* request log: tick the request was set */
    uint8_t queue[LINK_QUEUE_DEPTH][LINK_PACKET_SIZE];
    uint8_t q_head, q_count;
    uint8_t kb[LINK_PACKET_SIZE]; /* current keyboard packet, 01 mods k1..k6 */
    uint8_t cons[4];              /* consumer bits r2..r5 */
    uint8_t reply[1u + LINK_PACKET_SIZE]; /* marker + up to 8 payload bytes */
    uint8_t reply_len, reply_pos;
    bool reply_active;
    uint8_t notify_cmd;         /* 0, or the notification command whose value byte comes next */
    uint32_t rec_now;           /* tick of the latest byte or queued packet (radio record timestamps) */

    /* Radio status */
    uint8_t active_slot;        /* 0-3, or LINK_NO_SLOT */
    bool pairing;               /* a pair was requested or the radio advertises */
    bool pairing_active;        /* the radio reported advertising */
    bool disconnected;
    uint32_t disconnected_since;
    bool link_wake;             /* a "connected" notification arrived (wakes the matrix task while armed) */

    /* Battery report (6) */
    uint8_t batt_reported;      /* LINK_BATTERY_NONE before the first report */
    bool batt_pending;

    /* Profile display (5.4, 5.5) */
    uint8_t display_slot;
    uint32_t display_until;
    bool display_on;

    /* Attention back-off (5.6) */
    uint8_t backoff;            /* pulses since the last reset */
    uint32_t last_pulse;
    bool pulsed;
} link_t;

extern link_t g_link;

/* Reset everything (power-on state). */
void link_init(link_t *l);

/* After STOP (hybrid.md 9.4 step 3): everything except "hello seen" and the battery report history. */
void link_reset_after_stop(link_t *l);

/* ---- SPI1 interrupt side ------------------------------------------------------------------------- */

/* One received byte. Returns true when a reply starts: the caller writes l->reply[0] (0xAA) to the data
 * register and enables the transmit-empty interrupt. `now` = tick ms (for notifications). */
bool link_rx(link_t *l, uint8_t byte, uint32_t now);

/* Transmit-empty: the next byte to load. *last = true when this is the trailing 0x00 (reply finished:
 * the caller disables the transmit-empty interrupt). */
uint8_t link_tx_next(link_t *l, bool *last);

/* Drop a half-sent reply (OFF idle-exchange timeout, 8.4); the caller resets the data register to 0x00. */
void link_discard_reply(link_t *l);

/* ---- Task side --------------------------------------------------------------------------------------- */

/* Input packets (5.3). Keyboard: modifier byte + 6 slots. Return false when dropped: a consumer usage not in
 * the radio's map. While a control request is pending the event is discarded (returns true). */
bool link_queue_keyboard(link_t *l, uint8_t mods, const uint8_t keys[6]);
bool link_queue_consumer(link_t *l, uint16_t usage);

/* Consumer usage -> (byte index 0-3 for r2..r5, bit). False if not in the map. 0 is the release. */
bool link_consumer_bit(uint16_t usage, uint8_t *byte, uint8_t *bit);

/* Why a profile request for `slot` would be refused now (5.5): 0 = accepted, else the request log's 0x21
 * argument (radio_record.h: reason << 4, the pending kind in the low nibble for reason 2). */
uint8_t link_refusal(const link_t *l, uint8_t slot);

/* Request a profile (5.5 step 3, the atomic part). Refused (false) if slot > 3, no hello, or a request is
 * pending. Profile display until now + 3 s. Request log: queued, or refused with the reason. */
bool link_request_profile(link_t *l, uint8_t slot, bool pair, uint32_t now);

/* Idle request. replace = true: replaces any request (power-off 8.3 step 4); else only if none is pending.
 * Resets the attention back-off. Returns true if the idle request is now pending. Request log: replaced and
 * queued, or refused (another request pending). */
bool link_request_idle(link_t *l, bool replace);

/* Clear the control request (OFF idle-exchange timeout, 8.4). Request log: dropped. */
void link_clear_request(link_t *l);

/* The same without taking the lock (callers that already mask interrupts: hybrid_hw.c, link resets). */
void link_drop_request(link_t *l, uint32_t now);

/* Request log (usb.md 7.5 sub 0x06): a request pending more than 10 s is logged once as dropped (0x25) and kept
 * (no behaviour change). Called on every scan-task pass. */
void link_check_stale(link_t *l, uint32_t now);

/* Battery level reported (6): remember and mark pending. */
void link_report_battery(link_t *l, uint8_t level);

/* Something for the radio to fetch (input queue, control request, battery report). */
bool link_has_work(const link_t *l);

/* Attention pulse due (5.6): hello seen, work pending, rate limit (5 ms for the first 5 pulses since the last
 * back-off reset, then 100 ms). If due, records the pulse (call under no lock: it locks itself). The caller
 * then pulses PB6 for the attention pulse length (hybrid_hw.h). Radio record: pulses or suppressed counted. */
bool link_attention_take(link_t *l, uint32_t now);

/* Radio record (usb.md 7.5 sub 0x05, radio_record.h): the link-derived state bytes (link state, profile, flags
 * pairing/connected/hello), an event with those bytes refreshed, and an SPI overrun or framing error (SPI1
 * interrupt). Task callers hold LINK_LOCK(). */
void link_record_state(const link_t *l);
void link_record_event(const link_t *l, uint8_t code, uint32_t now);
void link_spi_error(link_t *l, uint32_t now);

/* Profile display state at `now` (expires by time). */
bool link_display_active(const link_t *l, uint32_t now);
void link_display_show(link_t *l, uint8_t slot, uint32_t now);

#endif /* HYBRID_LINK_H */
