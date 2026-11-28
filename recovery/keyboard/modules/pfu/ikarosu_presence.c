/* Physical presence chord: see ikarosu_presence.h and docs/presence.md. */
#include "ikarosu_presence.h"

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

#ifdef IKAROSU_PRESENCE
/* ---- keyboard glue ---------------------------------------------------------------------------------- */
#include <stdbool.h>

#include "FreeRTOS.h"
#include "task.h"
#include "hooks.h"
#include "layers.h"

static uint32_t now_ms(void) { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }

static bool presence_matrix_change(uint8_t row, uint8_t col, bool pressed) {
    int16_t pos = keyboard_get_flat_key_index(row, col);
    taskENTER_CRITICAL();
    presence_key(pos, pressed, now_ms());
    taskEXIT_CRITICAL();
    return false; /* the keys still type as usual */
}
DMK_HOOK_SUBSCRIBER(ikarosu_presence_hooks, .matrix_change = presence_matrix_change);

int ikarosu_presence_request(presence_kind_t kind, uint32_t tag) {
    int ok;
    taskENTER_CRITICAL();
    ok = presence_request(kind, tag, now_ms());
    taskEXIT_CRITICAL();
    return ok;
}

uint32_t ikarosu_presence_held_ms(void) {
    uint32_t t;
    taskENTER_CRITICAL();
    t = presence_held_ms(now_ms());
    taskEXIT_CRITICAL();
    return t;
}

/* indicators_system (patches/0009): the presence states drive the LEDs; then ANSI mode's blink. Blue (0):
 * slow blink while a request waits for the chord, on while the chord is held, fast blink while a grant is open.
 * Orange (1): fast blink during a conflict. */
#ifdef IKAROSU_ANSI
extern bool ikarosu_ansi_led_override(uint8_t index, uint32_t now_ms, bool *on);
#endif
bool ikarosu_led_override(uint8_t index, uint32_t now, bool *on) {
    int st;
    taskENTER_CRITICAL();
    st = presence_led_state(now);
    taskEXIT_CRITICAL();
    bool fast = ((now / 250U) & 1U) == 0;
    if (st == 3) {
        *on = index == 1 && fast;
        return true;
    }
    if (index == 0 && st) {
        *on = st == 1 ? true : st == 2 ? fast : ((now / 500U) & 1U) == 0;
        return true;
    }
#ifdef IKAROSU_ANSI
    return ikarosu_ansi_led_override(index, now, on);
#else
    return false;
#endif
}
#endif
