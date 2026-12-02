/*
 * The hybrid module's task side (archived-docs/20261202/spec/hybrid.md 3-12): the scan-task hooks (power service, clock switch,
 * button, critical battery, sleep, power-off, soft-OFF, STOP), the link service, output selection and the
 * Bluetooth keys (keys/output.h), the LED overrides, and the settings-record save (main variant).
 *
 * Who runs what: everything that waits (power-off procedure, OFF and sleep services, STOP) runs in the scan task.
 * The key task only makes requests (profile select/pair, toggle output, displays) and claims a power-off, which the
 * scan task then carries out at its next pass (design choice, firmware/QUESTIONS.md H-list).
 *
 * SPDX-License-Identifier: MIT
 */
#include <string.h>

#include "app.h"
#include "cm0plus.h"
#include "hybrid_hw.h"
#include "hybrid_link.h"
#include "hybrid_logic.h"
#include "indicators.h"
#include "output.h"
#include "platform.h"
#include "radio_record.h"
#include "scan.h"
#include "settings_needs.h"
#include "settings_record.h"

#if !defined(IKAROSU_VARIANT_RECOVERY)
#include "eeprom_word.h"
#include "settings_writer.h"
#endif

#define CRITICAL_DEEP_MS     180000u
#define DRAIN_MS             40u
#define FOLLOWUP_WAIT_MS     100u
#define OFF_IDLE_PASSES_MIN  1500u
#define OFF_IDLE_PASSES_MAX  3000u
#define SOFT_OFF_PERIOD_MS   50u
#define OFF_IDLE_REPEAT_MS   3000u
#define SLEEP_IDLE_REPEAT_MS 200u
#define SLEEP_IDLE_TIMES     6u
#define WAKE_SETTLE_MS       10u

typedef struct {
    volatile bool powered;     /* ON (or asleep); false = OFF */
    volatile bool off_claimed; /* power-off in progress (claimed by the key or scan task) */
    bool off_deep_req;
    bool off_from_battery;
    bool deep;
    volatile bool sleeping;
    bool sleep_critical;
    bool sleep_bat;
    uint32_t sleep_since;
    uint32_t sleep_idle_last;
    uint8_t sleep_idle_count;
    uint32_t probe_last;
    volatile bool sleep_req;
    volatile bool wake_req;
    volatile bool critical;
    uint32_t critical_since;
    volatile bool auto_due;
    bool src_known, src_bat;   /* link service power-source tracking */
    bool clock_bat;            /* the clock tree in use */
    hyb_btn_t btn;
    hyb_offbtn_t offbtn;
    bool idle_retry;
    bool off_exch;
    uint32_t off_exch_t0;
    uint32_t off_last_idle;
    hyb_batt_t batt;
    uint32_t batt_last;
    bool out_known, out_bt;    /* radio record: output as last recorded */
    volatile bool batt_display;
    volatile uint32_t batt_display_start;
} hyb_t;

static hyb_t H;

static const uint8_t deep_minutes[10] = {0u, 1u, 3u, 5u, 10u, 20u, 30u, 40u, 50u, 60u};

static uint32_t now_ms(void) { return (uint32_t)xTaskGetTickCount(); }

/* ---- settings: the last-used profile and the output choice ---------------------------------------------- */

#if !defined(IKAROSU_VARIANT_RECOVERY)
static volatile bool s_settings_changed;
static volatile uint32_t s_settings_changed_at;
#endif

/* A settings-record field changed: main marks the record for the deferred save; recovery keeps it in RAM only
 * (the recovery variant never writes the record). Called inside LINK_LOCK(). */
static void settings_changed(bool changed, uint32_t now)
{
#if !defined(IKAROSU_VARIANT_RECOVERY)
    if (changed) {
        s_settings_changed_at = now;
        s_settings_changed = true;
    }
#else
    (void)changed;
    (void)now;
#endif
}

/* Remember the profile (hybrid.md 5.5 step 5, 5.7 step 3, 11). */
static void remember_profile(uint8_t slot)
{
    uint32_t now = now_ms();
    LINK_LOCK();
    settings_changed(settings_record_set_last_profile(slot), now);
    LINK_UNLOCK();
}

#if !defined(IKAROSU_VARIANT_RECOVERY)
static settings_writer_t s_writer;

static void snapshot(settings_t *out)
{
    taskENTER_CRITICAL();
    memcpy(out, &g_settings, sizeof *out);
    taskEXIT_CRITICAL();
}

static const settings_writer_io_t s_io = {eeprom_word_read, eeprom_word_write, snapshot};

/* USB task, every pass (tasks.md USB loop step 6), on battery too. True while a save is being written. */
bool settings_save_service(uint32_t now)
{
    if (s_settings_changed) {
        taskENTER_CRITICAL();
        uint32_t at = s_settings_changed_at;
        s_settings_changed = false;
        taskEXIT_CRITICAL();
        settings_writer_mark(&s_writer, at);
    }
    (void)settings_writer_service(&s_writer, &s_io, now);
    return s_writer.active;
}
#endif

/* ---- small helpers ---------------------------------------------------------------------------------------- */

/* The output (hybrid.md 4): the stored choice, on either power source. */
static bool output_bt(void) { return g_settings.output_bt; }

/* ---- radio record (usb.md 7.5 sub 0x05) ------------------------------------------------------------------- */

/* The task-owned state: output, OFF flag (the STOP flag is sticky, set by RREC_EV_STOP). Under LINK_LOCK(). */
static void rec_task_state(void)
{
    rrec_output = output_bt() ? 1u : 0u;
    rrec.d.output = rrec_output;
    if (H.powered) {
        rrec.d.flags &= (uint8_t)~RREC_F_OFF;
    } else {
        rrec.d.flags |= RREC_F_OFF;
    }
}

/* A task-side event: the link and task state bytes refreshed; a timeout is also counted. */
static void rec_event(uint8_t code)
{
    uint32_t now = now_ms();
    LINK_LOCK();
    if (code == RREC_EV_TIMEOUT) {
        RREC_INC16(timeouts);
    } else if (code == RREC_EV_STOP) {
        rrec.d.flags |= RREC_F_STOP_SEEN;
    }
    rec_task_state();
    link_record_event(&g_link, code, now);
    LINK_UNLOCK();
}

/* Output changes (radio record event 9, request log 0x40) where they happen: set_output (any task). */
static void output_track(void)
{
    bool ob = output_bt(), changed = false;
    LINK_LOCK();
    if (!H.out_known) {
        H.out_known = true;
        H.out_bt = ob;
    } else if (ob != H.out_bt) {
        H.out_bt = ob;
        changed = true;
        rlog_put(RLOG_OUTPUT, ob ? 1u : 0u, now_ms());
    }
    LINK_UNLOCK();
    if (changed) {
        rec_event(RREC_EV_OUTPUT);
    }
}

/* Set the output choice (hybrid.md 4): only the user's keys get here (profile and pair requests, the toggle,
 * Fn+Ctrl+0). Saved like the last-used profile. */
static void set_output(bool bt)
{
    uint32_t now = now_ms();
    LINK_LOCK();
    settings_changed(settings_record_set_output_bt(bt), now);
    LINK_UNLOCK();
    output_track();
}

/* After a sub 0x03 clear (radio_record.c). */
void rrec_hook_refresh(void)
{
    LINK_LOCK();
    rec_task_state();
    link_record_state(&g_link);
    LINK_UNLOCK();
}

static void attention(uint32_t now)
{
    if (link_attention_take(&g_link, now)) {
        hyb_attention_pulse();
    }
}

/* All-released keyboard state and consumer release on the current output. */
static void send_released(void)
{
    kb_report_t r;
    memset(&r, 0, sizeof r);
    (void)report_keyboard(&r);
    (void)report_consumer(0u);
}

/* Let the radio fetch the queued packets: service the link every 1 ms for up to `ms`. */
static void drain(uint32_t ms)
{
    for (uint32_t i = 0; i < ms && g_link.q_count; i++) {
        attention(now_ms());
        vTaskDelay(1);
    }
    if (g_link.q_count) {
        rec_event(RREC_EV_TIMEOUT); /* the radio did not fetch the queue in time */
    }
}

static uint8_t connected_or_last(void)
{
    uint8_t s = g_link.active_slot;
    return s <= 3u ? s : (uint8_t)(g_settings.last_profile & 3u);
}

static void notify_scan(void)
{
    if (scan_task_handle) {
        xTaskNotifyGive(scan_task_handle);
    }
}

/* ---- requests (any task) ---------------------------------------------------------------------------------- */

/* Request a profile (5.5). */
static bool profile_request(uint8_t slot, bool pair)
{
    uint8_t why = link_refusal(&g_link, slot);
    if (why) {
        LINK_LOCK();
        rlog_refused(why, now_ms());     /* request log (usb.md 7.5 sub 0x06) */
        LINK_UNLOCK();
        return false;
    }
    send_released();                     /* 1 */
    set_output(true);                    /* 2: output choice Bluetooth, on either power source */
    if (!link_request_profile(&g_link, slot, pair, now_ms())) { /* 3 */
        return false;
    }
    LINK_LOCK();                         /* 4 */
    H.auto_due = false;
    g_link.disconnected = false;
    LINK_UNLOCK();
    if (H.sleeping) {
        H.wake_req = true;
        notify_scan();
    }
    remember_profile(slot);              /* 5 */
    return true;
}

/* Power-off request (8.3): claimed atomically; the scan task carries it out. */
static bool request_power_off(bool deep)
{
    bool ok = false;
    LINK_LOCK();
    if (H.powered && !H.off_claimed && !(deep && !hyb_pin_battery())) {
        H.off_claimed = true;
        H.off_deep_req = deep;
        ok = true;
    }
    LINK_UNLOCK();
    if (ok) {
        notify_scan();
    }
    return ok;
}

/* Sleep request (8.2): power OFF unless matrix wake is set. */
static void request_sleep(void)
{
    if (g_settings.matrix_wake) {
        H.sleep_req = true;
        notify_scan();
    } else {
        (void)request_power_off(false);
    }
}

/* Toggle output (4), and Fn+Ctrl+0 (`to_usb_only`: never sets Bluetooth). Either power source. */
static void toggle_output(bool to_usb_only)
{
    send_released();                                            /* 1 */
    if (output_bt()) {                                          /* 2 */
        drain(DRAIN_MS);
        (void)link_request_idle(&g_link, false);
        set_output(false);
    } else if (!to_usb_only && g_link.hello) {                  /* 3 */
        set_output(true);
        (void)profile_request(g_settings.last_profile & 3u, false);
    }
    send_released();                                            /* 4 */
}

static void show_profile(void)
{
    uint8_t s = connected_or_last();
    LINK_LOCK();
    link_display_show(&g_link, s, now_ms());
    LINK_UNLOCK();
}

static void show_battery(void)
{
    H.batt_display_start = now_ms();
    H.batt_display = true;
}

/* ---- keys/output.h ---------------------------------------------------------------------------------------- */

bool output_is_bluetooth(void) { return output_bt(); }
bool output_on_battery(void) { return hyb_pin_battery(); }
bool output_hybrid_powered(void) { return H.powered; }
bool scan_hook_output_bluetooth(void) { return output_bt(); }

void output_toggle(void) { toggle_output(true); } /* Fn+Ctrl+0 (keys.c): sets USB only */

/* Request log (usb.md 7.5 sub 0x06): every press of 0x7E02-0x7E11 that reaches the key hooks (keys.c). */
void output_key_pressed(uint16_t code)
{
    bool profile = (code >= 0x7E02u && code <= 0x7E09u) || code == 0x7E0Du || code == 0x7E0Fu;
    uint32_t now = now_ms();
    LINK_LOCK();
    rlog_put(profile ? RLOG_KEY_PROFILE : RLOG_KEY_OTHER, (uint8_t)(code - 0x7E00u), now);
    LINK_UNLOCK();
}

void output_bluetooth_key(uint16_t code)
{
    if (code >= 0x7E02u && code <= 0x7E05u) {
        (void)profile_request((uint8_t)(code - 0x7E02u), false);
    } else if (code >= 0x7E06u && code <= 0x7E09u) {
        (void)profile_request((uint8_t)(code - 0x7E06u), true);
    } else {
        switch (code) {
        case 0x7E0Au: show_battery(); break;
        case 0x7E0Bu: (void)request_power_off(false); break;
        case 0x7E0Cu: request_sleep(); break;
        case 0x7E0Du: (void)profile_request(connected_or_last(), true); break;
        case 0x7E0Eu: show_profile(); break;
        case 0x7E0Fu: (void)profile_request((uint8_t)((connected_or_last() + 1u) & 3u), false); break;
        case 0x7E10u: toggle_output(false); break;
        default: break;
        }
    }
}

bool output_bluetooth_keyboard(const kb_report_t *r) { return link_queue_keyboard(&g_link, r->mods, r->slots); }
bool output_bluetooth_consumer(uint16_t usage) { return link_queue_consumer(&g_link, usage); }

static void led_inputs(hyb_led_in_t *in, uint32_t now)
{
    memset(in, 0, sizeof *in);
    in->now = now;
    in->flags = g_settings.indicator_flags;
    in->off = !H.powered;
    in->off_led0 = H.offbtn.led0;
    in->off_orange = H.offbtn.orange;
    in->off_in_progress = H.off_claimed;
    in->on_battery = hyb_pin_battery();
    in->critical = H.critical;
    in->sleeping = H.sleeping;
    in->level = hyb_pin_level();
    in->batt_display = H.batt_display;
    in->batt_display_start = H.batt_display_start;
    in->pairing = g_link.pairing;
    in->pairing_active = g_link.pairing_active;
    in->profile_display = link_display_active(&g_link, now);
    in->profile_display_start = g_link.display_until - LINK_PROFILE_DISPLAY_MS;
    in->profile_slot = g_link.display_slot;
}

bool output_led_override(unsigned led, uint32_t now_ms_, bool *on)
{
    hyb_led_in_t in;
    led_inputs(&in, now_ms_);
    return hyb_led_override(&in, led, on);
}

uint32_t output_led_period_ms(void)
{
    hyb_led_in_t in;
    led_inputs(&in, now_ms());
    return hyb_led_period(&in);
}

/* ---- link service (5.7), scan task ------------------------------------------------------------------------ */

static void link_service(uint32_t now, bool bat)
{
    /* 1. Power source. */
    if (!H.src_known) {
        H.src_known = true;
        H.src_bat = bat;
    } else if (bat != H.src_bat) {
        H.src_bat = bat;
        {
            LINK_LOCK();
            rlog_put(RLOG_POWER, bat ? 1u : 0u, now);
            LINK_UNLOCK();
        }
        rec_event(RREC_EV_POWER);
        /* hybrid.md 4: a power change never changes the output. To battery with output Bluetooth: reconnect the
         * last-used profile (automatic selection). To USB power: nothing; a Bluetooth connection stays up. */
        if (bat && output_bt()) {
            H.auto_due = true;
        }
    }
    /* Radio record: the first pass records the output (later changes are tracked where they happen). */
    output_track();
    /* 2. Automatic selection. */
    if (H.powered && !H.sleeping && !H.off_claimed && output_bt() && H.auto_due && g_link.hello &&
        g_link.req == LINK_REQ_NONE) {
        (void)profile_request(g_settings.last_profile & 3u, false);
    }
    /* 3. A connected profile becomes the last-used one. */
    uint8_t s = g_link.active_slot;
    if (s <= 3u && s != g_settings.last_profile) {
        remember_profile(s);
    }
    /* 4. Battery, once per second. */
    if ((uint32_t)(now - H.batt_last) >= 1000u) {
        H.batt_last = now;
        uint8_t level = hyb_pin_level();
        if (hyb_batt_sample(&H.batt, level)) {
            link_report_battery(&g_link, level);
        }
    }
    /* 5. Attention. */
    attention(now);
}

/* ---- wake, sleep, power-off, OFF -------------------------------------------------------------------------- */

/* Radio wake (8.5). */
static void radio_wake(void)
{
    for (uint32_t i = 0; i < FOLLOWUP_WAIT_MS && g_link.req == LINK_REQ_IDLE && g_link.req_polled; i++) {
        attention(now_ms());
        vTaskDelay(1);
    }
    if (g_link.req == LINK_REQ_IDLE && g_link.req_polled) {
        rec_event(RREC_EV_TIMEOUT);
        platform_reset_why(PLATFORM_RESET_RADIO); /* the radio is unresponsive */
    }
    if (output_bt() && g_link.active_slot > 3u && !g_link.pairing && g_link.req != LINK_REQ_SELECT &&
        g_link.req != LINK_REQ_PAIR) {
        H.auto_due = true;
    }
    LINK_LOCK();
    g_link.disconnected = false;
    g_link.link_wake = false;
    if (g_link.req == LINK_REQ_IDLE && !g_link.req_polled) {
        link_drop_request(&g_link, now_ms()); /* request log: dropped */
    }
    LINK_UNLOCK();
}

/* Matrix wake steps (8.2 leaving sleep, 9.4 step 6). */
static void wake_steps(void)
{
    rec_event(RREC_EV_WAKE);
    hyb_wake_irqs(false);
    H.sleeping = false;
    H.sleep_req = false;
    H.wake_req = false;
    memset(&H.btn, 0, sizeof H.btn);
    radio_wake();
    scan_sensor_on();
    vTaskDelay(WAKE_SETTLE_MS + 1u);
    scan_timer_rearm();
    (void)indicators_refresh(now_ms());
}

static void sleep_enter(bool critical, uint32_t now, bool bat)
{
    H.sleeping = true;
    H.sleep_critical = critical;
    H.sleep_since = now;
    H.sleep_bat = bat;
    H.probe_last = now;
    H.wake_req = false;
    LINK_LOCK();
    g_link.link_wake = false; /* only a "connected" that arrives while asleep wakes */
    LINK_UNLOCK();
    scan_timer_stop();
    hyb_wake_irqs(true);
    scan_sensor_off(false);
    scan_publish_released();
    H.sleep_idle_count = 0u;
    if (!critical) {
        H.auto_due = false; /* an idle exchange starts */
        (void)link_request_idle(&g_link, true);
        H.sleep_idle_count = 1u;
        H.sleep_idle_last = now;
    }
}

/* Asleep (8.2): one pass. */
static void sleep_service(uint32_t now, bool bat)
{
    bool wake = H.wake_req || bat != H.sleep_bat || (H.sleep_critical && !H.critical) ||
                (!H.sleep_critical && g_link.link_wake);
    if (wake) {
        wake_steps();
        return;
    }
    uint8_t di = g_settings.deep_index < 10u ? g_settings.deep_index : 2u;
    uint32_t mins = deep_minutes[di];
    if (bat && mins && !H.btn.down && (uint32_t)(now - H.sleep_since) >= mins * 60000u) {
        (void)request_power_off(false);
        return;
    }
    if (!H.sleep_critical && g_link.active_slot <= 3u && H.sleep_idle_count < SLEEP_IDLE_TIMES &&
        g_link.req == LINK_REQ_NONE && (uint32_t)(now - H.sleep_idle_last) >= SLEEP_IDLE_REPEAT_MS) {
        (void)link_request_idle(&g_link, false);
        H.sleep_idle_count++;
        H.sleep_idle_last = now;
    }
    uint32_t wait = 1000u;
    if (g_settings.matrix_wake && !H.sleep_critical) {
        uint8_t hz = g_settings.sleep_probe_hz >= 1u && g_settings.sleep_probe_hz <= 10u ? g_settings.sleep_probe_hz : 1u;
        uint32_t period = 1000u / hz;
        uint32_t since = now - H.probe_last;
        if (since >= period) {
            H.probe_last = now;
            uint16_t scratch[5];
            scan_sensor_on();
            vTaskDelay(WAKE_SETTLE_MS + 1u);
            bool any = scan_probe_pass(scratch);
            scan_sensor_off(false);
            if (any) {
                wake_steps();
                return;
            }
            since = 0u;
        }
        wait = period - since;
    }
    if (H.btn.down) {
        wait = wait < 20u ? wait : 20u; /* a long press fires at 2000 ms */
    }
    if (g_link.req != LINK_REQ_NONE) {
        wait = wait < 5u ? wait : 5u;   /* an idle exchange is running */
    }
    (void)ulTaskNotifyTake(pdTRUE, (TickType_t)(wait ? wait : 1u));
}

static void off_enter(uint32_t now)
{
    scan_timer_stop();
    scan_publish_released();
    scan_sensor_off(true);
    hyb_wake_irqs(true);
    hyb_offbtn_start(&H.offbtn);
    H.off_last_idle = now;
    H.idle_retry = false;
    H.off_exch = false;
}

/* Power-off procedure (8.3), scan task. */
static void power_off_procedure(void)
{
    bool start_bat = hyb_pin_battery();
    send_released();                                                   /* 2 */
    if (output_bt()) {
        drain(DRAIN_MS);
    }
    for (uint32_t i = 0; i < FOLLOWUP_WAIT_MS && g_link.req != LINK_REQ_NONE && g_link.req_polled; i++) { /* 3 */
        attention(now_ms());
        vTaskDelay(1);
    }
    if (g_link.req != LINK_REQ_NONE && g_link.req_polled) {
        rec_event(RREC_EV_TIMEOUT); /* the follow-up in flight never came */
    }
    (void)link_request_idle(&g_link, true);                            /* 4 (resets the back-off) */
    H.auto_due = false;
    bool done = false;
    for (uint32_t pass = 1u; pass <= OFF_IDLE_PASSES_MAX; pass++) {
        vTaskDelay(1);
        attention(now_ms());
        if (start_bat && !hyb_pin_battery()) {
            H.off_claimed = false; /* USB power appeared: stay ON */
            return;
        }
        if (pass >= OFF_IDLE_PASSES_MIN && g_link.req == LINK_REQ_NONE && g_link.active_slot > 3u &&
            !g_link.reply_active && !hyb_spi_busy()) {
            done = true;
            break;
        }
    }
    if (!done) {
        rec_event(RREC_EV_TIMEOUT); /* 3000 passes: OFF follows anyway */
    }
    LINK_LOCK();                                                       /* 5 */
    H.off_from_battery = start_bat;
    H.deep = H.off_deep_req || H.critical;
    H.sleeping = false;
    H.batt_display = false;
    H.powered = false;
    H.off_claimed = false;
    LINK_UNLOCK();
    rec_event(RREC_EV_OFF);
    off_enter(now_ms());
}

/* The OFF idle exchange: done when the follow-up went out. */
static bool off_exchange_done(void)
{
    return g_link.req == LINK_REQ_NONE && !g_link.reply_active && !hyb_spi_busy();
}

static void off_exchange_step(uint32_t now)
{
    if (!H.off_exch && (H.idle_retry || (uint32_t)(now - H.off_last_idle) >= OFF_IDLE_REPEAT_MS)) {
        (void)link_request_idle(&g_link, true);
        H.off_exch = true;
        H.off_exch_t0 = now;
        H.idle_retry = false;
    }
    if (H.off_exch) {
        attention(now);
        if (off_exchange_done()) {
            H.off_exch = false;
            H.off_last_idle = now;
        } else if ((uint32_t)(now - H.off_exch_t0) >= OFF_IDLE_REPEAT_MS) {
            rec_event(RREC_EV_TIMEOUT);
            hyb_link_discard(); /* discard the half-finished exchange */
            H.off_exch = false;
            H.off_last_idle = now;
        }
    }
}

/* OFF (8.4, 9): one pass. */
static void off_service(void)
{
    uint32_t now = now_ms();
    bool bat = hyb_pin_battery();
    if (H.off_from_battery && !bat) {
        platform_reset_why(PLATFORM_RESET_USB_OFF); /* USB power while OFF from battery */
    }
    if (bat) {
        H.off_from_battery = true;
        if (H.idle_retry || H.off_exch) {
            if (!H.off_exch) {
                off_exchange_step(now); /* starts it */
            }
            while (H.off_exch) {
                vTaskDelay(1);
                if (!hyb_pin_battery()) {
                    platform_reset_why(PLATFORM_RESET_USB_OFF);
                }
                off_exchange_step(now_ms());
            }
        }
        vTaskDelay(10); /* lets the USB task tear the device stack down first (usb.md 9.3) */
        rec_event(RREC_EV_STOP);
        {
            uint32_t m = cpu_irq_save();
            rrec_seal(now_ms()); /* nothing reseals during STOP */
            cpu_irq_restore(m);
        }
        bool wake = hyb_stop(H.deep, hyb_pin_button());
        /* 9.4 step 3, the task's part */
        memset(&H.btn, 0, sizeof H.btn);
        H.sleeping = false;
        H.off_claimed = false;
        H.auto_due = wake;
        H.idle_retry = !wake;
        hyb_offbtn_start(&H.offbtn);
        if (wake) {
            H.powered = true;
            H.critical = false;
            H.batt_last = now_ms();
            wake_steps();
        }
        return;
    }
    hyb_offbtn_event_t ev = hyb_offbtn_poll(&H.offbtn, &HYB_OFFBTN_MS, hyb_pin_button(), now);
    if (ev == HYB_OFFBTN_WAKE) {
        hyb_link_reset();
        H.off_exch = false;
        H.auto_due = true;
        H.powered = true;
        wake_steps();
        return;
    }
    if (ev == HYB_OFFBTN_RETRY) {
        H.idle_retry = true;
    }
    if (H.offbtn.state != HYB_OFF_WARN) {
        off_exchange_step(now);
    }
    (void)ulTaskNotifyTake(pdTRUE, (TickType_t)(H.off_exch ? 1u : SOFT_OFF_PERIOD_MS));
}

/* ---- buttons and critical battery (6, 12), scan task ----------------------------------------------------- */

static void long_action(void)
{
    switch (g_settings.long_action) {
    case 1u: request_sleep(); break;
    case 2u: (void)profile_request(connected_or_last(), true); break;
    default: (void)request_power_off(false); break;
    }
}

static void short_action(void)
{
    switch (g_settings.short_action) {
    case 1u: show_profile(); break;
    case 2u: show_battery(); break;
    case 3u: request_sleep(); break;
    case 4u: (void)profile_request((uint8_t)((connected_or_last() + 1u) & 3u), false); break;
    case 5u: toggle_output(false); break;
    default: break; /* 0 none; 6, 7 accepted, nothing */
    }
}

static void button_service(uint32_t now)
{
    bool also_wake;
    hyb_btn_event_t ev = hyb_btn_poll(&H.btn, hyb_pin_button(), now, &also_wake);
    if (H.critical) {
        if (ev == HYB_BTN_LONG) {
            (void)request_power_off(true);
        }
        return; /* short presses ignored */
    }
    if (H.sleeping) {
        if (also_wake) {
            H.wake_req = true;
        }
        if (ev == HYB_BTN_LONG) {
            long_action();
        }
        return;
    }
    if (ev == HYB_BTN_SHORT) {
        short_action();
    } else if (ev == HYB_BTN_LONG) {
        long_action();
    }
}

static void critical_service(uint32_t now, bool bat)
{
    bool crit = bat && hyb_pin_level() == 0u; /* PB9 low on battery, read live */
    if (crit && !H.critical) {
        H.critical = true;
        H.critical_since = now;
        if (H.sleeping) {
            H.sleep_critical = true;
        } else {
            sleep_enter(true, now, bat);
        }
    } else if (!crit && H.critical) {
        H.critical = false; /* the sleep service wakes */
    }
    if (H.critical && (uint32_t)(now - H.critical_since) >= CRITICAL_DEEP_MS) {
        (void)request_power_off(true);
    }
}

/* ---- scan hooks ------------------------------------------------------------------------------------------- */

void scan_hook_task_start(void)
{
    link_init(&g_link);
    memset(&H, 0, sizeof H);
    H.powered = true;
    H.auto_due = true; /* selection is due at reset */
    H.batt_last = now_ms();
    /* Radio record (usb.md 7.5 sub 0x05): before the SPI interrupt is enabled. The state bytes keep what they held
     * at the reset until the next link event. */
    rrec_power = hyb_pin_battery() ? 1u : 0u;
    rrec_output = output_bt() ? 1u : 0u; /* the stored output choice (hybrid.md 4) */
    rrec_boot(hyb_reset_csr(), now_ms());
    hyb_hw_init();
}

bool scan_hook_power_service(void)
{
    uint32_t now = now_ms();
    bool bat = hyb_pin_battery();
    rrec_power = bat ? 1u : 0u;
    rrec_output = output_bt() ? 1u : 0u;
    rrec_service(now); /* radio record: re-seal (CRC) when written */
    link_check_stale(&g_link, now); /* request log: a request pending > 10 s (logged once, kept) */
    if (!H.powered) {
        off_service();
        return false;
    }
    if (bat != H.clock_bat) {
        hyb_clock_switch(bat);
        H.clock_bat = bat;
    }
    if (!H.off_claimed) {
        critical_service(now, bat);
        button_service(now);
    }
    if (H.off_claimed) {
        power_off_procedure();
        return false;
    }
    link_service(now, bat);
    if (H.sleep_req && !H.sleeping) {
        H.sleep_req = false;
        sleep_enter(false, now, bat);
    }
    if (H.sleeping) {
        sleep_service(now, bat);
        return false;
    }
    if (H.batt_display && (uint32_t)(now - H.batt_display_start) >= HYB_BATTERY_DISPLAY_MS) {
        H.batt_display = false;
    }
    return true;
}
