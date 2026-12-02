/*
 * The radio link (archived-docs/20261202/spec/hybrid.md 5). See hybrid_link.h. The protocol was worked out by l3tnun (hhkb_hybrid,
 * MIT) and adapted by dmk (credited in CREDITS.md); this file is written from the behaviour spec only.
 *
 * SPDX-License-Identifier: MIT
 */
#include "hybrid_link.h"

#include <string.h>

#include "radio_record.h"

link_t g_link;

/* Consumer usages of the radio's own BLE report map, bit 0..7 of r2..r5 (5.3). */
static const uint16_t consumer_map[4][8] = {
    {0x06F, 0x070, 0x030, 0x0B7, 0x0E2, 0x0E9, 0x0EA, 0x0B8},
    {0x087, 0x18A, 0x192, 0x088, 0x196, 0x221, 0x223, 0x224},
    {0x225, 0x226, 0x227, 0x22A, 0x0CD, 0x0B5, 0x0B6, 0x153},
    {0x154, 0x155, 0x206, 0x0B2, 0x0B3, 0x0B4, 0x003, 0x152},
};

/* ---- radio record (usb.md 7.5 sub 0x05) -------------------------------------------------------------------- */

void link_record_state(const link_t *l)
{
    uint8_t st;
    if (l->reply_active) {
        st = RREC_LINK_REPLY;
    } else if (!l->hello) {
        st = RREC_LINK_NO_HELLO;
    } else if (l->req == LINK_REQ_NONE) {
        st = RREC_LINK_IDLE;
    } else {
        st = l->req_polled ? RREC_LINK_POLLED : RREC_LINK_PENDING;
    }
    rrec.d.link_state = st;
    rrec.d.profile = l->active_slot;
    uint8_t f = (uint8_t)(rrec.d.flags & (RREC_F_OFF | RREC_F_STOP_SEEN));
    if (l->pairing) {
        f |= RREC_F_PAIRING;
    }
    if (l->active_slot <= 3u) {
        f |= RREC_F_CONNECTED;
    }
    if (l->hello) {
        f |= RREC_F_HELLO;
    }
    rrec.d.flags = f;
    rrec_mark();
}

void link_record_event(const link_t *l, uint8_t code, uint32_t now)
{
    rrec_event(code, now);
    link_record_state(l);
}

/* Request log (usb.md 7.5 sub 0x06): pairing changes where they happen. */
static void pairing_set(link_t *l, bool on, uint32_t now)
{
    if (l->pairing != on) {
        rlog_put(RLOG_PAIRING, on ? 1u : 0u, now);
    }
    l->pairing = on;
}

/* Set the control request (any pending one is replaced): logged as replaced (old kind) and queued. */
static void req_set(link_t *l, uint8_t kind, uint8_t slot, uint32_t now)
{
    if (l->req != LINK_REQ_NONE) {
        rlog_put(RLOG_REPLACED, l->req, now);
    }
    l->req = kind;
    l->req_slot = slot;
    l->req_polled = false;
    l->req_stale = false;
    l->req_since = now;
    rlog_put(RLOG_QUEUED, (uint8_t)(slot << 4 | kind), now);
}

void link_drop_request(link_t *l, uint32_t now)
{
    if (l->req != LINK_REQ_NONE) {
        rlog_put(RLOG_DROPPED, l->req, now);
    }
    l->req = LINK_REQ_NONE;
    l->req_polled = false;
}

void link_spi_error(link_t *l, uint32_t now)
{
    RREC_INC16(spi_errors);
    link_record_event(l, RREC_EV_OVERRUN, now);
}

/* ---- packets and queue ---------------------------------------------------------------------------- */

static void kb_released(uint8_t p[LINK_PACKET_SIZE])
{
    memset(p, 0, LINK_PACKET_SIZE);
    p[0] = 0x01u;
}

static void consumer_packet(const link_t *l, uint8_t p[LINK_PACKET_SIZE])
{
    memset(p, 0, LINK_PACKET_SIZE);
    p[0] = 0x02u;
    memcpy(&p[1], l->cons, 4);
}

static void queue_clear(link_t *l)
{
    l->q_head = 0u;
    l->q_count = 0u;
}

static void queue_push_raw(link_t *l, const uint8_t p[LINK_PACKET_SIZE])
{
    uint8_t i = (uint8_t)((l->q_head + l->q_count) % LINK_QUEUE_DEPTH);
    memcpy(l->queue[i], p, LINK_PACKET_SIZE);
    l->q_count++;
}

/* The two latest full states: keyboard, then consumer (overflow resync and profile requests). */
static void queue_resync(link_t *l)
{
    uint8_t c[LINK_PACKET_SIZE];
    queue_clear(l);
    queue_push_raw(l, l->kb);
    consumer_packet(l, c);
    queue_push_raw(l, c);
}

static void queue_push(link_t *l, const uint8_t p[LINK_PACKET_SIZE])
{
    RREC_INC16(queued);
    if (l->q_count >= LINK_QUEUE_DEPTH) {
        queue_resync(l); /* radio stalled: the new packet's content is in the latest states */
        RREC_INC16(overflows);
        link_record_event(l, RREC_EV_OVERFLOW, l->rec_now);
    } else {
        queue_push_raw(l, p);
    }
    l->backoff = 0u; /* every packet queued resets the attention back-off */
}

/* ---- init ------------------------------------------------------------------------------------------- */

void link_init(link_t *l)
{
    memset(l, 0, sizeof *l);
    kb_released(l->kb);
    l->active_slot = LINK_NO_SLOT;
    l->batt_reported = LINK_BATTERY_NONE;
}

void link_reset_after_stop(link_t *l)
{
    uint32_t now = rrec_now();
    link_drop_request(l, now); /* request log: a pending request is dropped by the reset */
    pairing_set(l, false, now);
    bool hello = l->hello;
    uint8_t batt = l->batt_reported;
    bool batt_pending = l->batt_pending;
    uint32_t last_pulse = l->last_pulse;
    bool pulsed = l->pulsed;
    link_init(l);
    l->hello = hello;
    l->batt_reported = batt;
    l->batt_pending = batt_pending;
    l->last_pulse = last_pulse;
    l->pulsed = pulsed;
}

/* ---- SPI interrupt side ------------------------------------------------------------------------------ */

/* The payload is already in l->reply[1..n] (command_reply writes it there: no reply is active when a command is
 * handled, link_rx). */
static bool reply_go(link_t *l, uint8_t n)
{
    l->reply[0] = LINK_REPLY_MARKER;
    l->reply_len = (uint8_t)(n + 1u);
    l->reply_pos = 1u; /* reply[0] goes to the data register now */
    l->reply_active = true;
    return true;
}

static void notification(link_t *l, uint8_t value, uint32_t now)
{
    rrec.d.last_notify = value; /* the full value byte, e.g. 0x13 = connected to slot 1 */
    rlog_put(RLOG_NOTIFY, value, now);
    if (value == 0x02u) { /* pairing started (advertising) */
        pairing_set(l, true, now);
        l->pairing_active = true;
        l->active_slot = LINK_NO_SLOT;
    } else if (value == 0x01u) { /* disconnected */
        pairing_set(l, false, now);
        l->pairing_active = false;
        l->active_slot = LINK_NO_SLOT;
        l->disconnected = true;
        l->disconnected_since = now;
    } else if ((value & 0x0Fu) == 0x03u && (value >> 4) <= 3u) { /* connected to profile s */
        uint8_t s = (uint8_t)(value >> 4);
        pairing_set(l, false, now);
        l->pairing_active = false;
        l->active_slot = s;
        l->disconnected = false;
        l->link_wake = true;
        link_display_show(l, s, now);
        if (l->batt_reported != LINK_BATTERY_NONE) {
            l->batt_pending = true;
        }
    }
    link_record_event(l, RREC_EV_NOTIFY, now);
}

static bool command_reply(link_t *l, uint8_t cmd, uint32_t now)
{
    uint8_t *p = &l->reply[1];
    switch (cmd) {
    case LINK_CMD_HELLO:
        l->hello = true;
        p[0] = LINK_HELLO_REPLY;
        return reply_go(l, 1u);
    case LINK_CMD_POLL:
        if (l->req != LINK_REQ_NONE) {
            memset(p, 0, LINK_PACKET_SIZE);
            p[0] = l->req == LINK_REQ_SELECT ? 0x10u : 0x40u;
            if (!l->req_polled) {
                rlog_put(RLOG_POLLED, l->req, now); /* the first poll of this request */
            }
            l->req_polled = true;
        } else if (l->batt_pending) {
            memset(p, 0, LINK_PACKET_SIZE);
            p[0] = 0x80u;
            l->batt_pending = false;
        } else {
            const uint8_t *src = l->kb;
            if (l->q_count) {
                RREC_INC16(fetched);
                src = l->queue[l->q_head];
                l->q_head = (uint8_t)((l->q_head + 1u) % LINK_QUEUE_DEPTH);
                l->q_count--;
            }
            memcpy(p, src, LINK_PACKET_SIZE);
        }
        return reply_go(l, LINK_PACKET_SIZE);
    case LINK_CMD_FOLLOW_PI:
    case LINK_CMD_FOLLOW_SEL: { /* the follow-up of a polled pair/idle (PI) or select (SEL) request */
        bool sel = cmd == LINK_CMD_FOLLOW_SEL;
        bool match = sel ? l->req == LINK_REQ_SELECT : (l->req == LINK_REQ_PAIR || l->req == LINK_REQ_IDLE);
        if (!match || !l->req_polled) {
            return false;
        }
        uint8_t n = 1u;
        if (sel) {
            p[0] = l->req_slot;
        } else {
            p[0] = l->req == LINK_REQ_PAIR ? 0x01u : 0x10u;
            p[1] = l->req == LINK_REQ_PAIR ? l->req_slot : 0x00u;
            n = 2u;
        }
        rlog_put(RLOG_COMPLETED, l->req, now);
        l->req = LINK_REQ_NONE;
        l->req_polled = false;
        return reply_go(l, n);
    }
    case LINK_CMD_BATTERY:
        p[0] = l->batt_reported;
        return reply_go(l, 1u);
    case 0x83u:
    case 0x85u:
    case 0x61u:
    case 0x93u:
        l->notify_cmd = cmd;
        return false;
    default: /* 0x00 and unknown commands: no reply */
        return false;
    }
}

static bool command(link_t *l, uint8_t cmd, uint32_t now)
{
    bool reply = command_reply(l, cmd, now);
    if (cmd != 0x00u && !l->notify_cmd) {
        /* a command from the radio (a notification prefix just set notify_cmd: it is recorded with its value
         * byte; notify_cmd is always 0 on entry, link_rx), after its effect, so the state bytes show the reply
         * in progress */
        rrec.d.last_cmd = cmd;
        link_record_event(l, cmd == LINK_CMD_HELLO ? RREC_EV_HELLO : RREC_EV_COMMAND, now);
    }
    return reply;
}

bool link_rx(link_t *l, uint8_t byte, uint32_t now)
{
    l->backoff = 0u; /* every received byte resets the attention back-off */
    l->rec_now = now;
    rrec_rx_byte(now);
    if (l->notify_cmd) {
        uint8_t cmd = l->notify_cmd;
        l->notify_cmd = 0u;
        if (cmd == LINK_CMD_NOTIFY) {
            notification(l, byte, now);
        }
        return false;
    }
    if (l->reply_active) {
        return false; /* bytes during a reply (incl. a command at the start of the next exchange) are ignored */
    }
    return command(l, byte, now);
}

uint8_t link_tx_next(link_t *l, bool *last)
{
    if (l->reply_active && l->reply_pos < l->reply_len) {
        *last = false;
        return l->reply[l->reply_pos++];
    }
    if (l->reply_active) { /* the last payload byte went out: the exchange is complete */
        l->reply_active = false;
        RREC_INC16(exchanges);
        link_record_event(l, RREC_EV_REPLY, l->rec_now);
    }
    l->reply_active = false;
    *last = true;
    return 0x00u;
}

void link_discard_reply(link_t *l)
{
    LINK_LOCK();
    l->reply_active = false;
    l->reply_pos = 0u;
    l->reply_len = 0u;
    LINK_UNLOCK();
}

/* ---- task side ---------------------------------------------------------------------------------------- */

bool link_consumer_bit(uint16_t usage, uint8_t *byte, uint8_t *bit)
{
    for (uint8_t i = 0; i < 4u; i++) {
        for (uint8_t b = 0; b < 8u; b++) {
            if (consumer_map[i][b] == usage) {
                *byte = i;
                *bit = b;
                return true;
            }
        }
    }
    return false;
}

bool link_queue_keyboard(link_t *l, uint8_t mods, const uint8_t keys[6])
{
    LINK_LOCK();
    l->rec_now = rrec_now();
    if (l->req == LINK_REQ_NONE) {
        l->kb[0] = 0x01u;
        l->kb[1] = mods;
        memcpy(&l->kb[2], keys, 6);
        queue_push(l, l->kb);
    }
    LINK_UNLOCK();
    return true;
}

bool link_queue_consumer(link_t *l, uint16_t usage)
{
    uint8_t byte = 0u, bit = 0u;
    if (usage != 0u && !link_consumer_bit(usage, &byte, &bit)) {
        return false; /* not in the radio's map: dropped */
    }
    LINK_LOCK();
    l->rec_now = rrec_now();
    if (l->req == LINK_REQ_NONE) {
        memset(l->cons, 0, sizeof l->cons);
        if (usage != 0u) {
            l->cons[byte] = (uint8_t)(1u << bit);
        }
        uint8_t p[LINK_PACKET_SIZE];
        consumer_packet(l, p);
        queue_push(l, p);
    }
    LINK_UNLOCK();
    return true;
}

uint8_t link_refusal(const link_t *l, uint8_t slot)
{
    if (slot > 3u) {
        return RLOG_R_SLOT << 4;
    }
    if (!l->hello) {
        return RLOG_R_NO_HELLO << 4;
    }
    if (l->req != LINK_REQ_NONE) {
        return (uint8_t)(RLOG_R_PENDING << 4 | (l->req & 0x0Fu));
    }
    return 0u;
}

bool link_request_profile(link_t *l, uint8_t slot, bool pair, uint32_t now)
{
    bool ok = false;
    LINK_LOCK();
    uint8_t why = link_refusal(l, slot);
    if (!why) {
        kb_released(l->kb);
        memset(l->cons, 0, sizeof l->cons);
        queue_resync(l);
        l->backoff = 0u;
        req_set(l, pair ? LINK_REQ_PAIR : LINK_REQ_SELECT, slot, now);
        pairing_set(l, pair, now);
        l->pairing_active = false;
        link_display_show(l, slot, now);
        ok = true;
    } else {
        rlog_refused(why, now);
    }
    LINK_UNLOCK();
    return ok;
}

bool link_request_idle(link_t *l, bool replace)
{
    bool ok;
    uint32_t now = rrec_now();
    LINK_LOCK();
    if (replace || l->req == LINK_REQ_NONE) {
        req_set(l, LINK_REQ_IDLE, 0u, now);
        l->backoff = 0u;
    } else {
        rlog_refused((uint8_t)(RLOG_R_PENDING << 4 | (l->req & 0x0Fu)), now);
    }
    ok = l->req == LINK_REQ_IDLE;
    LINK_UNLOCK();
    return ok;
}

void link_clear_request(link_t *l)
{
    uint32_t now = rrec_now();
    LINK_LOCK();
    link_drop_request(l, now);
    LINK_UNLOCK();
}

void link_check_stale(link_t *l, uint32_t now)
{
    LINK_LOCK();
    if (l->req != LINK_REQ_NONE && !l->req_stale && (uint32_t)(now - l->req_since) > RLOG_STALE_MS) {
        l->req_stale = true;
        rlog_put(RLOG_DROPPED, l->req, now); /* logged only: the request stays pending */
    }
    LINK_UNLOCK();
}

void link_report_battery(link_t *l, uint8_t level)
{
    LINK_LOCK();
    l->batt_reported = level;
    l->batt_pending = true;
    LINK_UNLOCK();
}

bool link_has_work(const link_t *l) { return l->q_count != 0u || l->req != LINK_REQ_NONE || l->batt_pending; }

bool link_attention_take(link_t *l, uint32_t now)
{
    bool due = false;
    LINK_LOCK();
    if (l->hello && link_has_work(l)) {
        uint32_t gap = l->backoff < 5u ? 5u : 100u;
        if (!l->pulsed || (uint32_t)(now - l->last_pulse) >= gap) {
            l->pulsed = true;
            l->last_pulse = now;
            if (l->backoff < 0xFFu) {
                l->backoff++;
            }
            due = true;
            RREC_INC16(pulses);
            link_record_event(l, RREC_EV_PULSE, now);
        } else {
            RREC_INC16(suppressed);
        }
    }
    LINK_UNLOCK();
    return due;
}

bool link_display_active(const link_t *l, uint32_t now)
{
    return l->display_on && (int32_t)(l->display_until - now) > 0;
}

void link_display_show(link_t *l, uint8_t slot, uint32_t now)
{
    l->display_slot = slot;
    l->display_until = now + LINK_PROFILE_DISPLAY_MS;
    l->display_on = true;
}
