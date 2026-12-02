/*
 * Physical presence chord (docs/presence.md): ported unchanged from recovery/keyboard/modules/pfu/ikarosu_presence.c
 * (ours). Portable core: time passed in; the glue (critical sections, the tick) is in keys/key_task.c.
 *
 * SPDX-License-Identifier: MIT
 */
#include "presence.h"

static uint8_t s_down;      /* physical keys held */
static uint8_t s_asdf;      /* bit i: key PRESENCE_POS_A + i held */
static uint8_t s_chord;     /* chord currently held (exactly A S D F) */
static uint8_t s_done;      /* this hold already completed (release to try again) */
static uint32_t s_chord_at; /* when the chord started */

static uint8_t s_pending;   /* presence_kind_t waiting for the chord */
static uint32_t s_pending_tag, s_pending_at;
static uint8_t s_grant;     /* presence_kind_t granted by the chord */
static uint32_t s_grant_tag, s_grant_until;
static uint8_t s_conflict;
static uint32_t s_conflict_until;
static uint32_t s_confirm_until; /* a grant taken at once by presence_grant_hook: show it briefly */

/* A grant the platform takes at once (Vial: unlock now, without waiting for the next request); 1 = taken. */
__attribute__((weak)) int presence_grant_hook(presence_kind_t kind, uint32_t now) {
    (void)kind;
    (void)now;
    return 0;
}

/* DIP SW1 ON (archived-docs/20261202/spec/dip.md "SW1-SW5", docs/presence.md "Bypass switch"): read at each request; 1 = ON. The
 * target glue (keys/key_task.c) reads PA3; weak default 0 (no switch: the chord as before). */
__attribute__((weak)) int presence_bypass_switch(void) {
    return 0;
}

static int before(uint32_t now, uint32_t until) { return (int32_t)(until - now) > 0; }

void presence_key(int pos, int pressed, uint32_t now) {
    if (pressed) {
        if (s_down < 255) s_down++;
    } else if (s_down) {
        s_down--;
    }
    if (pos >= PRESENCE_POS_A && pos <= PRESENCE_POS_F) {
        uint8_t bit = (uint8_t)(1U << (pos - PRESENCE_POS_A));
        if (pressed) s_asdf |= bit;
        else s_asdf &= (uint8_t)~bit;
    }
    int chord = s_down == 4 && s_asdf == 0x0F;
    if (chord && !s_chord) s_chord_at = now;
    if (!chord) s_done = 0;
    s_chord = (uint8_t)chord;
    presence_poll(now);
}

void presence_poll(uint32_t now) {
    if (s_conflict && !before(now, s_conflict_until)) s_conflict = 0;
    if (s_grant && !before(now, s_grant_until)) s_grant = PRESENCE_NONE;
    if (s_pending && (uint32_t)(now - s_pending_at) > PRESENCE_PENDING_MS) s_pending = PRESENCE_NONE;
    if (!s_chord || s_done || (uint32_t)(now - s_chord_at) < PRESENCE_HOLD_MS) return;
    s_done = 1;
    if (s_conflict || !s_pending) return; /* nothing (or a contested request) to confirm */
    if (presence_grant_hook((presence_kind_t)s_pending, now)) {
        s_pending = PRESENCE_NONE;
        s_confirm_until = now + 1500U;
        return;
    }
    s_grant = s_pending;
    s_grant_tag = s_pending_tag;
    s_grant_until = now + PRESENCE_GRANT_MS;
    s_pending = PRESENCE_NONE;
}

int presence_request(presence_kind_t kind, uint32_t tag, uint32_t now) {
    presence_poll(now);
    if (presence_bypass_switch()) {
        /* SW1 ON: granted at once, as if the chord had just been held for this request. A waiting request of
         * the same kind and tag is the one granted; a conflict or another pending request doesn't block it. */
        if (s_pending == (uint8_t)kind && s_pending_tag == tag) s_pending = PRESENCE_NONE;
        if (s_grant == kind && s_grant_tag == tag) s_grant = PRESENCE_NONE;
        (void)presence_grant_hook(kind, now); /* Vial: unlock now (and open the critical window) */
        s_confirm_until = now + 1500U;
        return 1;
    }
    if (s_conflict) return 0;
    if (s_grant == kind && s_grant_tag == tag) {
        s_grant = PRESENCE_NONE;
        return 1;
    }
    if (s_grant != PRESENCE_NONE || (s_pending && (s_pending != kind || s_pending_tag != tag))) {
        /* Another request is waiting for (or was granted by) the chord: refuse both, so a program can't
         * slip its own request under a chord the user made for something else. */
        s_pending = PRESENCE_NONE;
        s_grant = PRESENCE_NONE;
        s_conflict = 1;
        s_conflict_until = now + PRESENCE_CONFLICT_MS;
        return 0;
    }
    s_pending = (uint8_t)kind;
    s_pending_tag = tag;
    s_pending_at = now;
    return 0;
}

uint32_t presence_held_ms(uint32_t now) {
    if (!s_chord || s_done) return 0;
    uint32_t t = now - s_chord_at;
    return t > PRESENCE_HOLD_MS ? PRESENCE_HOLD_MS : t;
}

int presence_led_state(uint32_t now) {
    presence_poll(now);
    if (s_conflict) return 3;
    if (s_grant || before(now, s_confirm_until)) return 2;
    if (s_chord && !s_done) return 1;
    if (s_pending) return 4;
    return 0;
}
