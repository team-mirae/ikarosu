/*
 * The key task (tasks.md "Key task loop") and the target glue of the key engine: presence, bada-tide and reset
 * hooks, the LED refresh.
 *
 * SPDX-License-Identifier: MIT
 */
#include "app.h"
#include "gpio.h"
#include "platform.h"

#include "indicators.h"
#include "keymap.h"
#include "keymap_store.h"
#include "keys.h"
#include "kuv_os.h"
#include "output.h"
#include "presence.h"
#include "settings_needs.h"
#include "usb_state.h"

#if !defined(IKAROSU_VARIANT_RECOVERY)
#include "pfu_channel.h"
#endif

/* ---- key engine hooks ------------------------------------------------------------------------------- */

void keys_hook_presence(int k, bool pressed, uint32_t now)
{
    KUV_CRITICAL_ENTER();
    presence_key(k, pressed, now);
    KUV_CRITICAL_EXIT();
}

void keys_hook_key_sent(uint16_t usage, bool pressed, uint32_t now)
{
#if !defined(IKAROSU_VARIANT_RECOVERY)
    tide_key_sent(usage, pressed, keys_mods(), now);
#else
    (void)usage;
    (void)pressed;
    (void)now;
#endif
}

void keys_hook_tide_sync(void)
{
#if !defined(IKAROSU_VARIANT_RECOVERY)
    tide_sync();
#endif
}

/* keys.md 12: held keys are not released first. The radio record is sealed (usb.md 7.5 sub 0x05). */
void keys_hook_reset(void)
{
    platform_hook_pre_reset(PLATFORM_RESET_REBOOT);
    platform_reboot();
}

/* ---- presence glue (everyone outside the key engine) ------------------------------------------------- */

/* DIP SW1 ON bypasses the chord (dip.md "SW1-SW5"): PA3 read now, at each request (dip_read_all bit 0). */
int presence_bypass_switch(void) { return (dip_read_all() & 0x01u) != 0u; }

int presence_request_now(presence_kind_t kind, uint32_t tag)
{
    int ok;
    KUV_CRITICAL_ENTER();
    ok = presence_request(kind, tag, kuv_now());
    KUV_CRITICAL_EXIT();
    return ok;
}

uint32_t presence_held_ms_now(void)
{
    uint32_t t;
    KUV_CRITICAL_ENTER();
    t = presence_held_ms(kuv_now());
    KUV_CRITICAL_EXIT();
    return t;
}

void presence_poll_now(void)
{
    KUV_CRITICAL_ENTER();
    presence_poll(kuv_now());
    KUV_CRITICAL_EXIT();
}

int presence_led_state_now(void)
{
    int st;
    KUV_CRITICAL_ENTER();
    st = presence_led_state(kuv_now());
    KUV_CRITICAL_EXIT();
    return st;
}

/* ---- LEDs (indicators.md) ----------------------------------------------------------------------------- */

static volatile uint8_t s_host_leds;

void indicators_set_host_leds(uint8_t leds) { s_host_leds = leds; }

uint32_t indicators_refresh(uint32_t now)
{
    ind_inputs_t in;
    bool on[2];
    in.now = now;
    in.power_saving_active = usb_power_saving_leds_off();
    in.presence = presence_led_state_now();
#if !defined(IKAROSU_VARIANT_RECOVERY)
    in.ansi = ansi_on();
#else
    in.ansi = false;
#endif
    for (unsigned i = 0; i < 2u; i++) {
        uint8_t m = settings_led_mode(i);
        in.mode[i] = m <= 4u ? m : (i == 0u ? 2u : 3u);
    }
    in.caps = (s_host_leds & 0x02u) != 0;
    in.layers = keys_layer_state();
    in.default_layer = keys_default_layer();
    in.suspended = usb_state_suspended();
    KUV_CRITICAL_ENTER(); /* two writers (key task, USB task): one decision at a time */
    uint32_t edge = indicators_compute(&in, on);
    led_set(0, on[0]);
    led_set(1, on[1]);
    KUV_CRITICAL_EXIT();
    uint32_t period = output_led_period_ms();
    uint32_t next = now + (period ? period : 1u);
    if (edge && (int32_t)(edge - next) < 0) {
        next = edge;
    }
    return next;
}

/* ---- the task ------------------------------------------------------------------------------------------ */

void key_task(void *arg)
{
    (void)arg;
    keys_init();
#if !defined(IKAROSU_VARIANT_RECOVERY)
    keymap_store_load(); /* the keymap is loaded before the first event is processed (tasks.md) */
#endif
    for (;;) {
        uint32_t now = kuv_now();
        uint32_t wake = indicators_refresh(now);
        int32_t wait = (int32_t)(wake - now);
        row_event_t ev;
        if (xQueueReceive(matrix_queue, &ev, (TickType_t)(wait > 0 ? wait : 1)) == pdTRUE) {
            do {
                keys_row(row_event_row(&ev), row_event_cols(&ev), (ev.info & ROW_EVENT_FIRST) != 0, kuv_now());
            } while (xQueueReceive(matrix_queue, &ev, 0) == pdTRUE);
            keys_round_end();
        }
    }
}
