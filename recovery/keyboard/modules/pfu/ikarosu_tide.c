/*
 * bada-tide, keyboard side (docs/tide.md). Portable: no hardware access, compiled for the keyboard and for
 * host tests. The caller passes the time in milliseconds.
 *
 * Stateless by design: nothing here is ever written to flash or EEPROM. A harness holds a lease that it
 * starts with hello and renews with every state message; when it stops (crash, quit, unplug) the lease
 * runs out and the keyboard behaves as if tide never happened. A reset or power cycle clears everything.
 *
 *   AA AA F1 01 02 <major> <minor>          hello: start or renew the lease
 *       reply 55 55 F1 <st> 01 06 <major> <minor> <features> <lease ms LE16> <reserved 0>
 *       st 0 = ok; 1 = unsupported major (the reply still carries ours)
 *   AA AA F1 02 03 <mode> <profile> <caps>  state: the harness's full current state; renews the lease
 *       reply 55 55 F1 <st> 02 05 <mode> <profile> <caps> <remaining ms LE16>
 *       st 0 = ok; 2 = no lease (send hello first); 3 = bad value
 *   AA AA F1 03 00                          status: read-only, does not renew
 *       reply 55 55 F1 00 03 06 <active> <remaining ms LE16> <mode> <profile> <caps>
 * mode: 0 = muhenkan, 1 = henkan. profile: index into the harness's cycle, 0xFF = none. caps: bit 0 = on.
 * Any other sub-command: status 1. Replies are always 64 bytes.
 */
#include <stdint.h>
#include <string.h>

#include "ikarosu_tide.h"

static uint32_t s_until;   /* lease end, ms */
static uint8_t s_held;     /* a lease was granted since boot (s_until is meaningful) */
static uint8_t s_mode, s_profile = 0xFF, s_caps;

static uint32_t remaining(uint32_t now) {
    if (!s_held) return 0;
    int32_t left = (int32_t)(s_until - now);
    return left > 0 ? (uint32_t)left : 0;
}

int ikarosu_tide_active(uint32_t now_ms) { return remaining(now_ms) > 0; }

void ikarosu_tide_state(uint32_t now_ms, uint8_t *mode, uint8_t *profile, uint8_t *caps) {
    int on = ikarosu_tide_active(now_ms);
    if (mode) *mode = on ? s_mode : 0;
    if (profile) *profile = on ? s_profile : 0xFF;
    if (caps) *caps = on ? s_caps : 0;
}

static void renew(uint32_t now) {
    s_until = now + TIDE_LEASE_MS;
    s_held = 1;
}

int ikarosu_tide_handle(const uint8_t *req, uint8_t *reply, uint32_t now) {
    if (req[0] != 0xAA || req[1] != 0xAA || req[2] != 0xF1) return 0;
    const uint8_t sub = req[3], len = req[4];
    memset(reply, 0, 64);
    reply[0] = 0x55;
    reply[1] = 0x55;
    reply[2] = 0xF1;
    reply[4] = sub;
    uint8_t *out = reply + 6, st = 1, n = 0;

    if (!ikarosu_tide_active(now)) { /* an expired lease forgets the harness's state */
        s_mode = 0;
        s_profile = 0xFF;
        s_caps = 0;
    }
    if (sub == 0x01 && len == 2) {
        st = req[5] == TIDE_MAJOR ? 0 : 1;
        if (st == 0) renew(now);
        out[0] = TIDE_MAJOR;
        out[1] = TIDE_MINOR;
        out[2] = TIDE_FEATURES;
        out[3] = (uint8_t)TIDE_LEASE_MS;
        out[4] = (uint8_t)(TIDE_LEASE_MS >> 8);
        n = 6;
    } else if (sub == 0x02 && len == 3) {
        if (!ikarosu_tide_active(now)) {
            st = 2;
        } else if (req[5] > 1 || (req[7] & ~1U)) {
            st = 3;
        } else {
            s_mode = req[5];
            s_profile = req[6];
            s_caps = req[7];
            renew(now);
            st = 0;
        }
        uint32_t left = remaining(now);
        out[0] = s_mode;
        out[1] = s_profile;
        out[2] = s_caps;
        out[3] = (uint8_t)left;
        out[4] = (uint8_t)(left >> 8);
        n = 5;
    } else if (sub == 0x03 && len == 0) {
        uint32_t left = remaining(now);
        st = 0;
        out[0] = left > 0;
        out[1] = (uint8_t)left;
        out[2] = (uint8_t)(left >> 8);
        out[3] = s_mode;
        out[4] = s_profile;
        out[5] = s_caps;
        n = 6;
    }
    reply[3] = st;
    reply[5] = n;
    return 1;
}
