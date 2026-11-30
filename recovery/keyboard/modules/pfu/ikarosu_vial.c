/*
 * Vial unlock = the presence chord (main build; docs/presence.md). dmk answered "unlocked" to everything; here
 * every Vial/VIA write (keymap, macros, combos, layout options, settings, EEPROM reset, reboot) needs Vial to be
 * unlocked, and the switch-matrix query (which keys are down right now) is refused outright.
 *
 * Unlocking: Vial's own unlock (ikarosu's remap tool and CLI use it; vial.rocks: Security > Unlock) or simply a
 * refused write: either puts a Vial request in front of the chord (blue LED blinks slowly); hold A S D F, nothing
 * else, for 2 s, and Vial unlocks at once (the blue LED blinks fast for 1.5 s). It locks again after 10 minutes
 * without a write, on Vial's Lock, and at every reset.
 *
 * Critical writes need a fresh chord every time, unlocked or not: any write whose old or new keycode reaches a
 * hardware function (layer keys and layer-taps, Fn, Bluetooth/USB/ANSI/system custom keycodes, bootloader,
 * power/sleep), and the keymap/EEPROM resets and reboot. A refused critical write queues a critical request; after
 * the chord, critical writes are accepted for 10 s (one send's batch).
 */
#if defined(VIAL) && defined(IKAROSU_PRESENCE)
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "ikarosu_presence.h"

extern int ikarosu_presence_request(presence_kind_t kind, uint32_t tag);
extern uint32_t ikarosu_presence_held_ms(void);

#define VIAL_IDLE_LOCK_MS (10U * 60U * 1000U)
#define UNLOCK_COUNTER_MAX 50

static bool s_unlocked, s_in_progress;
static TickType_t s_last_write, s_critical_until;
static bool s_critical;

static bool unlocked(void) {
    if (s_unlocked && (TickType_t)(xTaskGetTickCount() - s_last_write) > pdMS_TO_TICKS(VIAL_IDLE_LOCK_MS))
        s_unlocked = false;
    return s_unlocked;
}

static bool try_unlock(void) {
    if (unlocked()) return true;
    if (ikarosu_presence_request(PRESENCE_VIAL, 0)) {
        s_unlocked = true;
        s_in_progress = false;
        s_last_write = xTaskGetTickCount();
    }
    return s_unlocked;
}

static bool is_write(const uint8_t *r) {
    switch (r[0]) {
    case 0x03: /* set keyboard value */
    case 0x05: /* dynamic keymap set keycode */
    case 0x06: /* dynamic keymap reset */
    case 0x07: /* custom set value */
    case 0x09: /* custom save */
    case 0x0A: /* EEPROM reset */
    case 0x0B: /* bootloader jump (a reset here) */
    case 0x0F: /* macro set buffer */
    case 0x10: /* macro reset */
    case 0x13: /* dynamic keymap set buffer */
    case 0x15: /* set encoder */
        return true;
    case 0xFE: /* Vial */
        if (r[1] == 0x04 || r[1] == 0x0B || r[1] == 0x0C) return true; /* set encoder, QMK settings set/reset */
        if (r[1] == 0x0D) return r[2] >= 2 && (r[2] & 1) == 0;         /* dynamic entry set ops */
        return false;
    default:
        return false;
    }
}

/* The chord confirmed a Vial request: unlock now (runs inside the presence critical section). A critical request
 * also opens the 10 s window for critical writes. */
int presence_grant_hook(presence_kind_t kind, uint32_t now) {
    (void)now;
    if (kind != PRESENCE_VIAL && kind != PRESENCE_VIAL_CRITICAL) return 0;
    s_unlocked = true;
    s_in_progress = false;
    s_last_write = xTaskGetTickCount();
    if (kind == PRESENCE_VIAL_CRITICAL) {
        s_critical = true;
        s_critical_until = s_last_write + pdMS_TO_TICKS(10000);
    }
    return 1;
}

/* VIA keycodes that reach a hardware function: layer-taps and layer keys (0x4000-0x5FFF, QK_BOOT 0x5C00 included),
 * dmk/ikarosu custom and system keycodes (0x7000-0x7FFF: Bluetooth, USB, ANSI, Sys, bootloader), Power and the
 * system power/sleep/wake usages. */
static bool critical_code(uint16_t c) {
    return (c >= 0x4000 && c <= 0x5FFF) || (c >= 0x7000 && c <= 0x7FFF) || c == 0x0066 || (c >= 0x00A5 && c <= 0x00A7);
}

#include "vial.h"
#include "layers.h"
static bool critical_at(uint8_t layer, uint8_t row, uint8_t col, uint16_t new_code) {
    int16_t ki = keyboard_get_flat_key_index(row, col);
    if (layer >= DYNAMIC_KEYMAP_MAX_LAYERS || ki < 0) return false; /* vial.c ignores it */
    return critical_code(new_code) || critical_code(to_via_keycode(dynamic_keymap[layer][ki]));
}

static bool is_critical(const uint8_t *r) {
    switch (r[0]) {
    case 0x05: return critical_at(r[1], r[2], r[3], (uint16_t)(r[4] << 8 | r[5]));
    case 0x06: case 0x0A: case 0x0B: return true; /* keymap reset, EEPROM reset, reboot */
    case 0x13: { /* set buffer: <offset 16> <size> <codes...>, as vial.c reads it */
        uint16_t start = (uint16_t)((r[1] << 8 | r[2]) / 2), matrix = (uint16_t)NUM_ROWS * NUM_COLS;
        uint8_t count = (uint8_t)((r[3] > 28 ? 28 : r[3]) / 2);
        for (uint8_t i = 0; i < count; i++) {
            uint16_t idx = start + i, pos = idx % matrix;
            if (critical_at((uint8_t)(idx / matrix), (uint8_t)(pos / NUM_COLS), (uint8_t)(pos % NUM_COLS),
                            (uint16_t)(r[4 + 2 * i] << 8 | r[5 + 2 * i])))
                return true;
        }
        return false;
    }
    default: return false;
    }
}

static bool critical_open(void) {
    if (s_critical && (int32_t)(xTaskGetTickCount() - s_critical_until) >= 0) s_critical = false;
    return s_critical;
}

/* Returns true if it answered the request itself (patches/0012 calls it first in vial_process_packet). */
bool ikarosu_vial_gate(const uint8_t *request, uint8_t *response) {
    if (request[0] == 0x02 && request[1] == 0x03) { /* switch matrix state: not offered */
        memset(response, 0, 32);
        response[0] = 0xFF;
        return true;
    }
    if (request[0] == 0xFE && request[1] >= 0x05 && request[1] <= 0x08) {
        memset(response, 0xFF, 32);
        if (request[1] == 0x08) { /* lock */
            s_unlocked = false;
            s_in_progress = false;
            return true;
        }
        if (request[1] == 0x06) { /* unlock start: queue a Vial request for the chord */
            s_in_progress = !try_unlock();
        } else if (request[1] == 0x07 && s_in_progress) { /* unlock poll */
            s_in_progress = !try_unlock();
        }
        response[0] = unlocked();
        response[1] = s_in_progress;
        if (request[1] == 0x05) { /* status: the unlock keys, as {row, col}: A {0,3}, S {0,2}, D {0,4}, F {0,5} */
            static const uint8_t keys[8] = {0, 3, 0, 2, 0, 4, 0, 5};
            memcpy(&response[2], keys, sizeof keys);
            /* ikarosu: seconds of the unlock left, for the remap app. Bytes 2-31 are all Vial's: 15 {row, col}
             * pairs, and Vial shows every pair without a 0xFF as a key to hold. So the two bytes go in the pairs
             * {0xFF, high} (bytes 28-29) and {0xFF, low} (30-31), which Vial skips. (Up to 2d29571 they were bytes
             * 30-31 as {high, low}: Vial highlighted matrix {0,0}, Control, while locked.) */
            uint32_t left = 0;
            if (unlocked()) {
                uint32_t idle = (uint32_t)((xTaskGetTickCount() - s_last_write) * portTICK_PERIOD_MS);
                left = idle < VIAL_IDLE_LOCK_MS ? (VIAL_IDLE_LOCK_MS - idle) / 1000U : 0;
            }
            response[29] = (uint8_t)(left >> 8);
            response[31] = (uint8_t)left;
        } else if (request[1] == 0x07) {
            uint32_t held = ikarosu_presence_held_ms();
            response[2] = (uint8_t)(UNLOCK_COUNTER_MAX - held * UNLOCK_COUNTER_MAX / PRESENCE_HOLD_MS);
            if (!s_in_progress) response[2] = 0;
        }
        return true;
    }
    if (is_write(request) && is_critical(request) && !critical_open()) {
        /* a fresh chord for this one, unlocked or not */
        (void)ikarosu_presence_request(PRESENCE_VIAL_CRITICAL, 0);
        memcpy(response, request, 32);
        response[0] = 0xFF;
        return true;
    }
    if (is_write(request)) {
        if (!try_unlock()) {
            memcpy(response, request, 32);
            response[0] = 0xFF; /* unhandled: locked */
            return true;
        }
        s_last_write = xTaskGetTickCount();
    }
    return false;
}
#endif
