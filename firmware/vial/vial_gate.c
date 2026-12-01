/*
 * Vial unlock = the presence chord (vial.md 6, docs/presence.md). Ported from our
 * recovery/keyboard/modules/pfu/ikarosu_vial.c with the time passed in.
 *
 * Every Vial/VIA write needs Vial to be unlocked; the switch-matrix query is refused outright. A refused write
 * (or Vial's own unlock) puts a Vial request in front of the chord; holding A S D F for 2 s unlocks at once. It
 * locks again after 10 minutes without a write, on Vial's Lock, and at every reset. Critical writes (old or new
 * keycode reaches a hardware function, keymap/EEPROM reset, reboot) need a fresh chord every time; after it,
 * critical writes are accepted for 10 s.
 *
 * SPDX-License-Identifier: MIT
 */
#include "vial.h"

#include <string.h>

#include "keymap.h"
#include "presence.h"
#include "vial_translate.h"

#define VIAL_IDLE_LOCK_MS   600000u
#define VIAL_CRITICAL_MS    10000u
#define UNLOCK_COUNTER_MAX  50u

static bool s_unlocked, s_in_progress, s_critical;
static uint32_t s_last_write, s_critical_until;

static bool unlocked(uint32_t now)
{
    if (s_unlocked && (uint32_t)(now - s_last_write) > VIAL_IDLE_LOCK_MS) {
        s_unlocked = false;
    }
    return s_unlocked;
}

static bool try_unlock(uint32_t now)
{
    /* A chord completed since the last key edge or LED refresh grants now, before a new request is made:
     * otherwise the grant would fire inside presence_request and leave a stray pending request behind. */
    presence_poll_now();
    if (unlocked(now)) {
        return true;
    }
    if (presence_request_now(PRESENCE_VIAL, 0)) {
        s_unlocked = true;
        s_in_progress = false;
        s_last_write = now;
    }
    return s_unlocked;
}

/* vial.md 6.2 */
static bool is_write(const uint8_t *r)
{
    switch (r[0]) {
    case 0x03: case 0x05: case 0x06: case 0x07: case 0x09: case 0x0A:
    case 0x0B: case 0x0F: case 0x10: case 0x13: case 0x15:
        return true;
    case 0xFE:
        if (r[1] == 0x04 || r[1] == 0x0B || r[1] == 0x0C) {
            return true;
        }
        return r[1] == 0x0D && r[2] >= 2u && (r[2] & 1u) == 0;
    default:
        return false;
    }
}

/* The chord confirmed a Vial request: unlock now (called inside the presence critical section). A critical
 * request also opens the 10 s window for critical writes. */
int presence_grant_hook(presence_kind_t kind, uint32_t now)
{
    if (kind != PRESENCE_VIAL && kind != PRESENCE_VIAL_CRITICAL) {
        return 0;
    }
    s_unlocked = true;
    s_in_progress = false;
    s_last_write = now;
    if (kind == PRESENCE_VIAL_CRITICAL) {
        s_critical = true;
        s_critical_until = now + VIAL_CRITICAL_MS;
    }
    return 1;
}

/* vial.md 6.3: layer-taps and layer keys (0x4000-0x5FFF, old QK_BOOT included), custom/Bluetooth/USB/ANSI/RGB/
 * reset/macros/MIDI (0x7000-0x7FFF), Power and system power/sleep/wake. */
static bool critical_code(uint16_t c)
{
    return (c >= 0x4000u && c <= 0x5FFFu) || (c >= 0x7000u && c <= 0x7FFFu) || c == 0x0066u ||
           (c >= 0x00A5u && c <= 0x00A7u);
}

static bool critical_at(unsigned layer, unsigned row, unsigned col, uint16_t new_code)
{
    int k = key_index(row, col);
    if (layer >= KEYMAP_LAYERS || k < 0) {
        return false; /* the command ignores it */
    }
    return critical_code(new_code) || critical_code(stored_to_via(keymap_get(layer, (unsigned)k)));
}

static bool is_critical(const uint8_t *r)
{
    switch (r[0]) {
    case 0x05:
        return critical_at(r[1], r[2], r[3], (uint16_t)(r[4] << 8 | r[5]));
    case 0x06: case 0x0A: case 0x0B:
        return true;
    case 0x13: { /* same addressing and clamping as the command */
        unsigned start = (unsigned)(r[1] << 8 | r[2]) / 2u, matrix = MATRIX_ROW_COUNT * MATRIX_COL_COUNT;
        unsigned count = (r[3] > 28u ? 28u : r[3]) / 2u;
        for (unsigned i = 0; i < count; i++) {
            unsigned idx = start + i, pos = idx % matrix;
            if (critical_at(idx / matrix, pos / MATRIX_COL_COUNT, pos % MATRIX_COL_COUNT,
                            (uint16_t)(r[4 + 2 * i] << 8 | r[5 + 2 * i]))) {
                return true;
            }
        }
        return false;
    }
    default:
        return false;
    }
}

static bool critical_open(uint32_t now)
{
    if (s_critical && (int32_t)(now - s_critical_until) >= 0) {
        s_critical = false;
    }
    return s_critical;
}

bool vial_gate(const uint8_t *req, uint8_t *resp, uint32_t now)
{
    /* 1. switch-matrix query: not offered */
    if (req[0] == 0x02 && req[1] == 0x03) {
        memset(resp, 0, VIAL_REPORT_LEN);
        resp[0] = 0xFF;
        return true;
    }
    /* 2. Vial 0x05-0x08 */
    if (req[0] == 0xFE && req[1] >= 0x05 && req[1] <= 0x08) {
        memset(resp, 0xFF, VIAL_REPORT_LEN);
        if (req[1] == 0x08) { /* lock */
            s_unlocked = false;
            s_in_progress = false;
            return true;
        }
        if (req[1] == 0x06) {
            s_in_progress = !try_unlock(now);
        } else if (req[1] == 0x07 && s_in_progress) {
            s_in_progress = !try_unlock(now);
        }
        resp[0] = unlocked(now) ? 1u : 0u;
        resp[1] = s_in_progress ? 1u : 0u;
        if (req[1] == 0x05) {
            /* the unlock keys as (row, col): A (0,3), S (0,2), D (0,4), F (0,5) */
            static const uint8_t keys[8] = {0, 3, 0, 2, 0, 4, 0, 5};
            memcpy(&resp[2], keys, sizeof keys);
            /* ikarosu: seconds of unlock left in the pairs {0xFF, high} (bytes 28-29) and {0xFF, low} (30-31),
             * which Vial skips */
            uint32_t left = 0;
            if (unlocked(now)) {
                uint32_t idle = now - s_last_write;
                left = idle < VIAL_IDLE_LOCK_MS ? (VIAL_IDLE_LOCK_MS - idle) / 1000u : 0u;
            }
            resp[29] = (uint8_t)(left >> 8);
            resp[31] = (uint8_t)left;
        } else if (req[1] == 0x07) {
            uint32_t held = presence_held_ms_now();
            resp[2] = s_in_progress ? (uint8_t)(UNLOCK_COUNTER_MAX - held * UNLOCK_COUNTER_MAX / PRESENCE_HOLD_MS)
                                    : 0u;
        }
        return true;
    }
    bool write = is_write(req);
    /* 3. a critical write with the window closed: a fresh chord for this one, unlocked or not */
    if (write && is_critical(req) && !critical_open(now)) {
        /* 1 only with DIP SW1 ON (the grant hook has then opened the window and unlocked): go on with this
         * write. Without SW1 a Vial grant is always taken by the hook when the chord completes, so 0 here. */
        if (!presence_request_now(PRESENCE_VIAL_CRITICAL, 0)) {
            memcpy(resp, req, VIAL_REPORT_LEN);
            resp[0] = 0xFF;
            return true;
        }
    }
    /* 4. write */
    if (write) {
        if (!try_unlock(now)) {
            memcpy(resp, req, VIAL_REPORT_LEN);
            resp[0] = 0xFF;
            return true;
        }
        s_last_write = now;
    }
    /* 5. read, or an allowed write */
    return false;
}
