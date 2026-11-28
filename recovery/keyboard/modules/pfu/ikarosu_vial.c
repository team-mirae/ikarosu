/*
 * Vial unlock = the presence chord (main build; docs/presence.md). dmk answered "unlocked" to everything; here
 * every Vial/VIA write (keymap, macros, combos, layout options, settings, EEPROM reset, reboot) needs Vial to be
 * unlocked, and the switch-matrix query (which keys are down right now) is refused outright.
 *
 * Unlocking: Vial's own unlock (ikarosu's remap tool and CLI use it; vial.rocks: Security > Unlock) or simply a
 * refused write: either puts a Vial request in front of the chord (blue LED blinks slowly); hold A S D F, nothing
 * else, for 2 s, and Vial unlocks at once (the blue LED blinks fast for 1.5 s). It locks again after 10 minutes without a write, on Vial's Lock, and at
 * every reset.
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
static TickType_t s_last_write;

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

/* The chord confirmed a Vial request: unlock now (runs inside the presence critical section). */
int presence_grant_hook(presence_kind_t kind, uint32_t now) {
    (void)now;
    if (kind != PRESENCE_VIAL) return 0;
    s_unlocked = true;
    s_in_progress = false;
    s_last_write = xTaskGetTickCount();
    return 1;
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
        } else if (request[1] == 0x07) {
            uint32_t held = ikarosu_presence_held_ms();
            response[2] = (uint8_t)(UNLOCK_COUNTER_MAX - held * UNLOCK_COUNTER_MAX / PRESENCE_HOLD_MS);
            if (!s_in_progress) response[2] = 0;
        }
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
