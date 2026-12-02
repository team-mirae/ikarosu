/*
 * Hybrid state machines without hardware (archived-docs/20261202/spec/hybrid.md 6, 8.4, 9.3, 10, 12). See hybrid_logic.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include "hybrid_logic.h"

/* ---- battery ---------------------------------------------------------------------------------------- */

uint8_t hyb_battery_level(bool on_battery, bool pb9, bool pb8, bool pb7)
{
    if (!on_battery) {
        return 100u;
    }
    if (!pb9) {
        return 0u;
    }
    if (!pb8) {
        return 5u;
    }
    if (!pb7) {
        return 15u;
    }
    return 100u;
}

bool hyb_batt_sample(hyb_batt_t *b, uint8_t level)
{
    if (b->count && b->candidate == level) {
        if (b->count < 3u) {
            b->count++;
        }
    } else {
        b->candidate = level;
        b->count = 1u;
    }
    if (b->count >= 3u && (!b->reported_valid || b->reported != level)) {
        b->reported_valid = true;
        b->reported = level;
        return true;
    }
    return false;
}

/* ---- button, ON ------------------------------------------------------------------------------------- */

hyb_btn_event_t hyb_btn_poll(hyb_btn_t *b, bool pressed, uint32_t now, bool *also_wake)
{
    *also_wake = false;
    if (pressed) {
        if (!b->down) {
            b->down = true;
            b->long_fired = false;
            b->t0 = now;
            return HYB_BTN_NONE;
        }
        if (!b->long_fired && (uint32_t)(now - b->t0) >= HYB_BTN_LONG_MS) {
            b->long_fired = true;
            return HYB_BTN_LONG;
        }
        return HYB_BTN_NONE;
    }
    if (!b->down) {
        return HYB_BTN_NONE;
    }
    b->down = false;
    if (b->long_fired) {
        return HYB_BTN_NONE;
    }
    uint32_t d = now - b->t0;
    *also_wake = d >= HYB_BTN_WAKE_MS;
    if (d <= HYB_BTN_SHORT_MS) {
        return HYB_BTN_SHORT;
    }
    return *also_wake ? HYB_BTN_RELEASE_100 : HYB_BTN_NONE;
}

uint32_t hyb_btn_held(const hyb_btn_t *b, uint32_t now) { return b->down ? now - b->t0 : 0u; }

/* ---- button, OFF ------------------------------------------------------------------------------------ */

const hyb_offbtn_times_t HYB_OFFBTN_MS = {1000u, 10000u, 3000u};
const hyb_offbtn_times_t HYB_OFFBTN_TICKS = {289u, 2890u, 867u};

void hyb_offbtn_start(hyb_offbtn_t *o)
{
    o->state = HYB_OFF_WAIT_RELEASE;
    o->t0 = 0u;
    o->led0 = false;
    o->orange = false;
}

hyb_offbtn_event_t hyb_offbtn_poll(hyb_offbtn_t *o, const hyb_offbtn_times_t *t, bool pressed, uint32_t now)
{
    switch (o->state) {
    case HYB_OFF_WAIT_RELEASE:
        if (!pressed) {
            o->state = HYB_OFF_IDLE;
        }
        return HYB_OFFBTN_NONE;
    case HYB_OFF_IDLE:
        if (pressed) {
            o->state = HYB_OFF_HELD;
            o->t0 = now;
        }
        return HYB_OFFBTN_NONE;
    case HYB_OFF_HELD: {
        uint32_t d = now - o->t0;
        if (!pressed) {
            o->led0 = false;
            o->state = HYB_OFF_IDLE;
            return (d >= t->wake && d < t->warn) ? HYB_OFFBTN_WAKE : HYB_OFFBTN_NONE;
        }
        if (d >= t->warn) {
            o->led0 = false;
            o->orange = true;
            o->t0 = now;
            o->state = HYB_OFF_WARN;
        } else {
            o->led0 = d >= t->wake;
        }
        return HYB_OFFBTN_NONE;
    }
    case HYB_OFF_WARN:
    default:
        if (o->orange && (uint32_t)(now - o->t0) >= t->orange) {
            o->orange = false;
        }
        if (!o->orange && !pressed) {
            o->state = HYB_OFF_IDLE;
            return HYB_OFFBTN_RETRY;
        }
        return HYB_OFFBTN_NONE;
    }
}

/* ---- LEDs ------------------------------------------------------------------------------------------- */

/* n blinks of 200 ms per 400 ms from `start`. */
static bool blinks(uint32_t now, uint32_t start, unsigned n)
{
    uint32_t t = now - start;
    return t / 400u < n && t % 400u < 200u;
}

static bool lowbat_active(const hyb_led_in_t *in)
{
    return (in->flags & HYB_FLAG_LOWBAT) && in->on_battery && in->level <= 15u;
}

static bool battdisp_active(const hyb_led_in_t *in)
{
    return (in->flags & HYB_FLAG_BATTERY) && in->batt_display &&
           (uint32_t)(in->now - in->batt_display_start) < HYB_BATTERY_DISPLAY_MS;
}

static unsigned level_blinks(uint8_t level)
{
    return level == 0u ? 1u : level <= 5u ? 2u : level <= 15u ? 3u : 4u;
}

bool hyb_led_override(const hyb_led_in_t *in, unsigned led, bool *on)
{
    uint32_t now = in->now;
    if (in->off) {
        *on = led == 0u ? in->off_led0 : in->off_orange;
        return true;
    }
    if (in->off_in_progress) {
        *on = led == 1u;
        return true;
    }
    if (in->critical && in->on_battery) {
        *on = led == 1u;
        return true;
    }
    if (in->sleeping) {
        *on = false;
        return true;
    }
    if (led == 1u) {
        if (battdisp_active(in)) {
            *on = blinks(now, in->batt_display_start, level_blinks(in->level));
            return true;
        }
        if (lowbat_active(in)) {
            if (in->level >= 15u) {
                *on = now % 30000u < 150u;
            } else {
                uint32_t p = now % 15000u;
                *on = p < 150u || (p >= 400u && p < 550u);
            }
            return true;
        }
        return false;
    }
    if ((in->flags & HYB_FLAG_PAIRING) && in->pairing) {
        uint32_t period = in->pairing_active ? 250u : 500u;
        *on = now % period < period / 2u;
        return true;
    }
    if ((in->flags & HYB_FLAG_PROFILE) && in->profile_display) {
        *on = blinks(now, in->profile_display_start, in->profile_slot + 1u);
        return true;
    }
    return false;
}

uint32_t hyb_led_period(const hyb_led_in_t *in)
{
    if (in->off || in->off_in_progress || battdisp_active(in) || lowbat_active(in) ||
        ((in->flags & HYB_FLAG_PAIRING) && in->pairing) || ((in->flags & HYB_FLAG_PROFILE) && in->profile_display)) {
        return 50u;
    }
    if (in->sleeping) {
        return 1000u;
    }
    return 250u;
}

/* ---- Attention pulse timing (5.6) ------------------------------------------------------------------------ */

void hyb_wait_up16(hyb_counter_fn read, uint32_t ticks)
{
    uint32_t last = read() & 0xFFFFu, done = 0u;
    while (done < ticks) {
        uint32_t now = read() & 0xFFFFu;
        done += (now - last) & 0xFFFFu;
        last = now;
    }
}

void hyb_wait_down(hyb_counter_fn read, uint32_t reload, uint32_t ticks)
{
    uint32_t last = read(), done = 0u;
    while (done < ticks) {
        uint32_t now = read();
        done += now <= last ? last - now : last + (reload + 1u) - now; /* one reload at most between reads */
        last = now;
    }
}

uint32_t hyb_cycles_for_us(uint32_t hz, uint32_t us)
{
    uint32_t per_ms = (hz + 999u) / 1000u; /* fits 32 bits for hz <= 40 MHz and us <= 10,000 */
    return (per_ms * us + 999u) / 1000u;
}
