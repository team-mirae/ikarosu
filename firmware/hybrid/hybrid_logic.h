/*
 * Hybrid state machines that need no hardware (archived-docs/20261202/spec/hybrid.md 6, 8, 10, 12): battery level and its 3-sample
 * report rule, the power button in the ON state, the button in OFF (soft-OFF in ms, STOP in LPTIM ticks), and the
 * LED overrides with their refresh period. Compiled on the host for the tests.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef HYBRID_LOGIC_H
#define HYBRID_LOGIC_H

#include <stdbool.h>
#include <stdint.h>

/* ---- Battery (6) --------------------------------------------------------------------------------------- */

/* Level from the threshold pins (true = pin high). On USB power always 100. */
uint8_t hyb_battery_level(bool on_battery, bool pb9, bool pb8, bool pb7);

typedef struct {
    uint8_t candidate;
    uint8_t count;
    bool reported_valid;
    uint8_t reported;
} hyb_batt_t;

/* One sample (once per second). True when `level` must be reported now: 3 consecutive equal samples that
 * differ from the last report (or the first report). */
bool hyb_batt_sample(hyb_batt_t *b, uint8_t level);

/* ---- Power button, ON state (12) ----------------------------------------------------------------------- */

#define HYB_BTN_LONG_MS   2000u
#define HYB_BTN_SHORT_MS  500u
#define HYB_BTN_WAKE_MS   100u

typedef enum {
    HYB_BTN_NONE = 0,
    HYB_BTN_SHORT,       /* released after <= 500 ms */
    HYB_BTN_LONG,        /* held 2000 ms (fires while held; the release is then ignored) */
    HYB_BTN_RELEASE_100, /* released after >= 100 ms without a long press (a sleep wake) */
} hyb_btn_event_t;

typedef struct {
    bool down;
    bool long_fired;
    uint32_t t0;
} hyb_btn_t;

/* Poll once per pass. A release can give SHORT and RELEASE_100 at once: *also_wake is set for >= 100 ms. */
hyb_btn_event_t hyb_btn_poll(hyb_btn_t *b, bool pressed, uint32_t now, bool *also_wake);

/* Milliseconds the button has been held (0 if up). */
uint32_t hyb_btn_held(const hyb_btn_t *b, uint32_t now);

/* ---- Power button while OFF (8.4 soft-OFF in ms; 9.3 STOP in LPTIM ticks) ------------------------------ */

typedef struct {
    uint32_t wake;   /* hold for "release to wake": 1000 ms / 289 ticks */
    uint32_t warn;   /* hold for the OFF warning: 10000 ms / 2890 ticks */
    uint32_t orange; /* warning length: 3000 ms / 867 ticks */
} hyb_offbtn_times_t;

extern const hyb_offbtn_times_t HYB_OFFBTN_MS;
extern const hyb_offbtn_times_t HYB_OFFBTN_TICKS;

typedef enum { HYB_OFF_WAIT_RELEASE = 0, HYB_OFF_IDLE, HYB_OFF_HELD, HYB_OFF_WARN } hyb_offbtn_state_t;

typedef enum {
    HYB_OFFBTN_NONE = 0,
    HYB_OFFBTN_WAKE,  /* released between `wake` and `warn` */
    HYB_OFFBTN_RETRY, /* the warning ran its time and the button was released: schedule an idle retry */
} hyb_offbtn_event_t;

typedef struct {
    uint8_t state;
    uint32_t t0;     /* press start, or warning start */
    bool led0;       /* "release to wake" */
    bool orange;     /* warning */
} hyb_offbtn_t;

/* Entering OFF: wait for the button (the one that caused OFF) to be released once. */
void hyb_offbtn_start(hyb_offbtn_t *o);
hyb_offbtn_event_t hyb_offbtn_poll(hyb_offbtn_t *o, const hyb_offbtn_times_t *t, bool pressed, uint32_t now);

/* ---- LED overrides (10) and refresh period -------------------------------------------------------------- */

#define HYB_FLAG_BATTERY   0x01u
#define HYB_FLAG_LOWBAT    0x02u
#define HYB_FLAG_PAIRING   0x04u
#define HYB_FLAG_PROFILE   0x08u

#define HYB_BATTERY_DISPLAY_MS 4000u

typedef struct {
    uint32_t now;
    uint8_t flags;            /* indicator flags (settings record, default 0x0F) */
    bool off;                 /* OFF (soft-OFF on USB) */
    bool off_led0;            /* "release to wake" */
    bool off_orange;          /* OFF warning */
    bool off_in_progress;
    bool on_battery;
    bool critical;
    bool sleeping;
    uint8_t level;            /* live level, 100 on USB power */
    bool batt_display;
    uint32_t batt_display_start;
    bool pairing;             /* requested or advertising */
    bool pairing_active;      /* advertising */
    bool profile_display;
    uint32_t profile_display_start;
    uint8_t profile_slot;
} hyb_led_in_t;

/* Rule 2 of indicators.md 4: true and *on set if this LED is overridden. */
bool hyb_led_override(const hyb_led_in_t *in, unsigned led, bool *on);

/* Refresh period: 50 ms while OFF or any animation is active, 1000 ms while sleeping, otherwise 250 ms. */
uint32_t hyb_led_period(const hyb_led_in_t *in);

/* ---- Attention pulse timing (5.6) ------------------------------------------------------------------------ */

/* Pulse length in µs: a build setting (firmware/build.sh IKAROSU_RADIO_PULSE_US), default 1600. */
#ifndef HYB_ATTN_PULSE_US
#define HYB_ATTN_PULSE_US 1600u
#endif
_Static_assert(HYB_ATTN_PULSE_US >= 50u && HYB_ATTN_PULSE_US <= 10000u, "attention pulse 50-10000 us");

/* TIM2 runs at 4 ticks per µs at both core clocks (its prescaler follows the clock, ec-scan.md). */
#define HYB_TIM2_TICKS_PER_US 4u

typedef uint32_t (*hyb_counter_fn)(void);

/* Busy-wait until `ticks` counts of a free-running 16-bit up-counter have elapsed (TIM2). */
void hyb_wait_up16(hyb_counter_fn read, uint32_t ticks);

/* Busy-wait until `ticks` counts of a down-counter that reloads with `reload` have elapsed (SysTick: counts
 * reload .. 0 at the core clock). The counter must be read at least once per period. */
void hyb_wait_down(hyb_counter_fn read, uint32_t reload, uint32_t ticks);

/* Core-clock cycles in `us` (rounded up), for the SysTick fallback. */
uint32_t hyb_cycles_for_us(uint32_t hz, uint32_t us);

/* What hyb_attention_pulse waits for a pulse of `us`: TIM2 ticks, or SysTick cycles at `hz`. One count more than
 * the length (the first read can fall anywhere inside a count), so the pulse is never shorter. */
static inline uint32_t hyb_attn_tim2_ticks(uint32_t us) { return us * HYB_TIM2_TICKS_PER_US + 1u; }
static inline uint32_t hyb_attn_systick_cycles(uint32_t hz, uint32_t us) { return hyb_cycles_for_us(hz, us) + 1u; }

#endif /* HYBRID_LOGIC_H */
