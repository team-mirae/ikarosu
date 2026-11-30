/*
 * bada-tide v2, keyboard side (docs/tide.md). Portable: no hardware access, compiled for the keyboard and for
 * host tests; the platform provides randomness, the pairing slots and the presence chord (ikarosu_tide.h).
 *
 * Only a paired harness gets a lease. Pairing needs the presence chord (A S D F held 2 s) and stores a 256-bit
 * key K in one of TIDE_SLOTS EEPROM slots; every session is a fresh challenge-response with HMAC-SHA-256, every
 * request after that carries a counter and a tag, and key events are encrypted with ChaCha20. All keys are
 * symmetric 256-bit (about 128-bit security against quantum attacks). Session state is RAM only.
 *
 *   AA AA F1 20 20 <K 32>                    pair: store K (refused with 5 until the presence chord confirms it)
 *       reply 55 55 F1 <st> 20 01 <slot>
 *   AA AA F1 21 00                           unpair all (presence chord): erase every slot, end the lease
 *   AA AA F1 22 11 <slot> <tag 16>           unpair one: tag = HMAC(K, "tide-unpair" Nk Nh)[0..16] for that slot's
 *       reply 55 55 F1 <st> 22 00              key; one try per hello (as auth); erases the slot, ends the lease
 *   AA AA F1 01 12 <major> <minor> <Nh 16>   hello: a new challenge; doesn't end a running session
 *       reply 55 55 F1 <st> 01 19 <major> <minor> <features> <lease ms LE16> <Nk 16> <Nh[0..4]>
 *   AA AA F1 02 11 <slot> <tag 16>           auth: tag = HMAC(K, "tide-auth" Nk Nh)[0..16]; one try per hello
 *       reply 55 55 F1 <st> 02 02 <remaining ms LE16>
 *       session keys: Kmac = HMAC(K, "tide-mac" Nk Nh), Kenc = HMAC(K, "tide-enc" Nk Nh)
 *   AA AA F1 03 14 <ctr LE32> <mode> <profile> <caps> <take> <tag 12>
 *       state: tag = HMAC(Kmac, 03 ctr mode profile caps take)[0..12], ctr above the last one; renews the lease
 *       reply 55 55 F1 <st> 03 06 E(<mode> <profile> <caps> <take> <remaining ms LE16>), nonce "R" ctr
 *   55 55 F1 00 10 0C <seq LE32> E(<usage> <edge> <mods> <time ms LE32> <flags>), nonce "E" seq
 *       key event, sent unasked while a lease holds; seq counts from 0 per session; flags bit 0 = dropped
 *   E(x) = x XOR ChaCha20(Kenc, nonce = <'R'|'E'> 00 00 00 <ctr|seq LE32> 00 00 00 00)
 *   st: 0 ok, 1 unsupported, 2 no session or challenge, 3 bad value (or no free slot), 4 blocked,
 *       5 presence chord needed, 6 authentication failed
 * Backstop: any other vendor command ends the lease and hello answers 4 for TIDE_BLOCK_MS. Refusal (ANSI mode,
 * Bluetooth output): the lease ends and hello answers 4 until it's over.
 */
#include <stdint.h>
#include <string.h>

#include "ikarosu_crypto.h"
#include "ikarosu_tide.h"

static uint32_t s_until;   /* lease end, ms */
static uint8_t s_held;     /* a session holds the lease */
static uint8_t s_mode, s_profile = 0xFF, s_caps, s_take;
static uint8_t s_kmac[32], s_kenc[32];
static uint32_t s_ctr;     /* last accepted request counter */
static uint8_t s_challenge, s_nk[16], s_nh[16];
static uint32_t s_block_until;
static uint8_t s_blocked, s_refused;

typedef struct { uint8_t usage, edge, mods; uint32_t time; } tide_event_t;
static tide_event_t s_q[TIDE_QUEUE];
static uint8_t s_q_head, s_q_count, s_dropped;
static uint32_t s_seq;

static void clear_queue(void) {
    s_q_head = s_q_count = 0;
    s_dropped = 0;
    s_seq = 0;
}

static void end_session(void) {
    s_held = 0;
    s_mode = 0;
    s_profile = 0xFF;
    s_caps = 0;
    s_take = 0;
    memset(s_kmac, 0, sizeof s_kmac);
    memset(s_kenc, 0, sizeof s_kenc);
    clear_queue();
}

static uint32_t remaining(uint32_t now) {
    if (!s_held) return 0;
    uint32_t left = s_until - now;
    if (left - 1U < TIDE_LEASE_MS) return left; /* 1..TIDE_LEASE_MS: also safe when the clock wraps */
    end_session();
    return 0;
}

int ikarosu_tide_active(uint32_t now_ms) { return remaining(now_ms) > 0; }

static int blocked(uint32_t now) {
    if (s_refused) return 1;
    if (s_blocked && s_block_until - now - 1U < TIDE_BLOCK_MS) return 1;
    s_blocked = 0;
    return 0;
}

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void crypt(uint8_t dir, uint32_t n, uint8_t *p, unsigned len) {
    uint8_t nonce[12] = {dir};
    put32(nonce + 4, n);
    ik_chacha20_xor(s_kenc, nonce, p, len);
}

static int all_zero(const uint8_t *p, unsigned n) {
    uint8_t d = 0;
    for (unsigned i = 0; i < n; i++) d |= p[i];
    return d == 0;
}

static uint8_t do_pair(const uint8_t key[32], uint8_t *slot_out) {
    if (all_zero(key, 32)) return 3;
    if (!ikarosu_tide_presence(0, get32(key))) return 5;
    uint8_t k[32];
    int free_slot = -1;
    for (unsigned i = 0; i < TIDE_SLOTS; i++) {
        if (!ikarosu_pair_load(i, k)) {
            if (free_slot < 0) free_slot = (int)i;
        } else if (ik_equal(k, key, 32)) {
            *slot_out = (uint8_t)i;
            memset(k, 0, sizeof k);
            return 0;
        }
    }
    memset(k, 0, sizeof k);
    if (free_slot < 0) return 3; /* full: unpair all first */
    if (!ikarosu_pair_store((unsigned)free_slot, key)) return 1;
    *slot_out = (uint8_t)free_slot;
    return 0;
}

int ikarosu_tide_handle(const uint8_t *req, unsigned req_len, uint8_t *reply, uint32_t now) {
    if (req_len < 5 || req[0] != 0xAA || req[1] != 0xAA || req[2] != 0xF1) return 0;
    const uint8_t sub = req[3], len = req[4];
    const uint8_t *in = req + 5;
    memset(reply, 0, 64);
    reply[0] = 0x55;
    reply[1] = 0x55;
    reply[2] = 0xF1;
    reply[4] = sub;
    uint8_t *out = reply + 6, st = 1, n = 0;
    if (5U + len > req_len || len > 59) { /* length beyond the report */
        reply[3] = 3;
        return 1;
    }
    (void)remaining(now); /* an expired lease ends here */

    if (sub == 0x20 && len == 32) { /* 0x2x: never confused with key events (sub 0x10) */
        st = do_pair(in, out);
        n = st == 0 ? 1 : 0;
    } else if (sub == 0x21 && len == 0) {
        st = 5;
        if (ikarosu_tide_presence(1, 0)) {
            static const uint8_t zero[32];
            st = 0;
            for (unsigned i = 0; i < TIDE_SLOTS; i++)
                if (!ikarosu_pair_store(i, zero)) st = 1;
            end_session();
        }
    } else if (sub == 0x01 && len == 18) {
        out[0] = TIDE_MAJOR;
        out[1] = TIDE_MINOR;
        out[2] = TIDE_FEATURES;
        put16(out + 3, TIDE_LEASE_MS);
        n = 5;
        if (in[0] != TIDE_MAJOR) {
            st = 1;
        } else if (blocked(now)) {
            st = 4;
        } else if (!ikarosu_random(s_nk, 16)) {
            st = 1;
            s_challenge = 0;
        } else {
            memcpy(s_nh, in + 2, 16);
            s_challenge = 1;
            memcpy(out + 5, s_nk, 16);
            memcpy(out + 21, s_nh, 4);
            n = 25;
            st = 0;
        }
    } else if ((sub == 0x02 || sub == 0x22) && len == 17) { /* auth, unpair one: the same proof, other label */
        uint8_t k[32], tag[32];
        if (blocked(now)) {
            st = 4;
        } else if (!s_challenge) {
            st = 2;
        } else {
            s_challenge = 0; /* one try per challenge */
            st = 6;
            if (in[0] < TIDE_SLOTS && ikarosu_pair_load(in[0], k)) {
                static const char la[] = "tide-auth", lu[] = "tide-unpair", lm[] = "tide-mac", le[] = "tide-enc";
                if (sub == 0x22)
                    ik_hmac(k, (const uint8_t *)lu, sizeof lu - 1, s_nk, 16, s_nh, 16, tag);
                else
                    ik_hmac(k, (const uint8_t *)la, sizeof la - 1, s_nk, 16, s_nh, 16, tag);
                if (ik_equal(tag, in + 1, 16) && sub == 0x22) {
                    static const uint8_t zero[32];
                    end_session();
                    st = ikarosu_pair_store(in[0], zero) ? 0 : 1;
                } else if (ik_equal(tag, in + 1, 16)) {
                    end_session();
                    ik_hmac(k, (const uint8_t *)lm, sizeof lm - 1, s_nk, 16, s_nh, 16, s_kmac);
                    ik_hmac(k, (const uint8_t *)le, sizeof le - 1, s_nk, 16, s_nh, 16, s_kenc);
                    s_ctr = 0;
                    s_held = 1;
                    s_until = now + TIDE_LEASE_MS;
                    put16(out, TIDE_LEASE_MS);
                    n = 2;
                    st = 0;
                }
            }
            memset(k, 0, sizeof k);
            memset(tag, 0, sizeof tag);
        }
    } else if (sub == 0x03 && len == 20) {
        uint8_t hdr[5] = {0x03}, tag[32];
        uint32_t ctr = get32(in);
        memcpy(hdr + 1, in, 4);
        if (!ikarosu_tide_active(now)) {
            st = 2;
        } else {
            ik_hmac(s_kmac, hdr, 5, in + 4, 4, NULL, 0, tag);
            if (!ik_equal(tag, in + 8, 12) || ctr <= s_ctr) {
                st = 6;
            } else if (in[4] > 1 || (in[6] & ~1U) || (in[7] & 0x80)) {
                st = 3;
            } else {
                s_ctr = ctr;
                s_mode = in[4];
                s_profile = in[5];
                s_caps = in[6];
                s_take = in[7];
                s_until = now + TIDE_LEASE_MS;
                out[0] = s_mode;
                out[1] = s_profile;
                out[2] = s_caps;
                out[3] = s_take;
                put16(out + 4, TIDE_LEASE_MS);
                crypt('R', ctr, out, 6);
                n = 6;
                st = 0;
            }
        }
    }
    reply[3] = st;
    reply[5] = n;
    return 1;
}

/* Language keys and Caps Lock, as HID usages, in take-bit order: 半角/全角, 無変換, 変換, カタカナ, 英数, かな,
 * Caps Lock. Returns the bit index, or -1. */
static int language_bit(uint16_t usage) {
    static const uint8_t keys[7] = {0x35, 0x8B, 0x8A, 0x88, 0x91, 0x90, 0x39};
    for (int i = 0; i < 7; i++)
        if (usage == keys[i]) return i;
    return -1;
}

int ikarosu_tide_taken(uint16_t usage, uint32_t now) {
    int b = language_bit(usage);
    return b >= 0 && ikarosu_tide_active(now) && (s_take >> b & 1);
}

void ikarosu_tide_key(uint16_t usage, int pressed, uint8_t mods, uint32_t now) {
    if (!ikarosu_tide_active(now) || language_bit(usage) < 0) return;
    if (s_q_count == TIDE_QUEUE) { /* full: drop the oldest, flag the next one sent */
        s_q_head = (uint8_t)((s_q_head + 1u) % TIDE_QUEUE);
        s_q_count--;
        s_dropped = 1;
    }
    tide_event_t *e = &s_q[(unsigned)(s_q_head + s_q_count) % TIDE_QUEUE];
    e->usage = (uint8_t)usage;
    e->edge = pressed ? 1 : 0;
    e->mods = mods;
    e->time = now;
    s_q_count++;
}

int ikarosu_tide_next_event(uint8_t *report, uint32_t now) {
    if (!ikarosu_tide_active(now)) {
        clear_queue();
        return 0;
    }
    if (!s_q_count) return 0;
    const tide_event_t *e = &s_q[s_q_head];
    memset(report, 0, 64);
    report[0] = 0x55;
    report[1] = 0x55;
    report[2] = 0xF1;
    report[4] = 0x10;
    report[5] = 12;
    put32(report + 6, s_seq);
    uint8_t *p = report + 10;
    p[0] = e->usage;
    p[1] = e->edge;
    p[2] = e->mods;
    put32(p + 3, e->time);
    p[7] = s_dropped;
    crypt('E', s_seq, p, 8);
    s_seq++;
    s_dropped = 0;
    s_q_head = (uint8_t)((s_q_head + 1u) % TIDE_QUEUE);
    s_q_count--;
    return 1;
}

void ikarosu_tide_other_command(uint32_t now) {
    end_session();
    s_challenge = 0;
    s_block_until = now + TIDE_BLOCK_MS;
    s_blocked = 1;
}

void ikarosu_tide_refuse(int on) {
    if (on && !s_refused) {
        end_session();
        s_challenge = 0;
    }
    s_refused = on ? 1 : 0;
}
